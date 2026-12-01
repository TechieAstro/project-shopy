package tests

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"github.com/project-shopy/gateway_integrations/internal/africastalking"
	"github.com/project-shopy/gateway_integrations/internal/daraja"
	"github.com/project-shopy/gateway_integrations/internal/etims"
	"github.com/project-shopy/gateway_integrations/internal/grpcserver"
	"github.com/project-shopy/gateway_integrations/internal/kafka"
	"github.com/project-shopy/gateway_integrations/internal/resilience"
	"github.com/project-shopy/gateway_integrations/internal/whatsapp"
	"google.golang.org/grpc"
	"google.golang.org/grpc/credentials/insecure"
)

func signHMAC(secret, body []byte) string {
	mac := hmac.New(sha256.New, secret)
	mac.Write(body)
	return hex.EncodeToString(mac.Sum(nil))
}

func TestMoneyParsingAndFormattingZeroFloats(t *testing.T) {
	cases := []struct {
		raw     string
		want    int64
		wantErr bool
	}{
		{"250.00", 25000, false},
		{"250", 25000, false},
		{"19.5", 1950, false},
		{"0.05", 5, false},
		{"1000000.99", 100000099, false},
		{"-10.00", 0, true},
		{"12.345", 0, true},
		{"abc", 0, true},
		{"", 0, true},
	}

	for _, tc := range cases {
		got, err := resilience.ParseDarajaAmountToCents(tc.raw)
		if (err != nil) != tc.wantErr {
			t.Fatalf("ParseDarajaAmountToCents(%q) err=%v wantErr=%v", tc.raw, err, tc.wantErr)
		}
		if !tc.wantErr && got != tc.want {
			t.Fatalf("ParseDarajaAmountToCents(%q) = %d, want %d", tc.raw, got, tc.want)
		}
	}

	if s := resilience.FormatCentsAsKESString(25005); s != "250.05" {
		t.Fatalf("unexpected formatted KES: %s", s)
	}
}

func TestDarajaDuplicateCallbacksAndSecurityValidation(t *testing.T) {
	secret := []byte("shopy-daraja-webhook-hmac-secret")
	broker := kafka.NewMemoryBroker()
	idem := resilience.NewMemoryIdempotencyStore()

	wh, err := daraja.NewWebhookHandler(secret, []string{"196.201.214.0/24", "127.0.0.1/32"}, idem, broker)
	if err != nil {
		t.Fatalf("NewWebhookHandler: %v", err)
	}

	stkBody := []byte(`{
		"Body": {
			"stkCallback": {
				"MerchantRequestID": "ORD-ZIM-001",
				"CheckoutRequestID": "ws_CO_01122026_123456",
				"ResultCode": 0,
				"ResultDesc": "The service request is processed successfully.",
				"CallbackMetadata": {
					"Item": [
						{"Name": "Amount", "Value": "150.00"},
						{"Name": "MpesaReceiptNumber", "Value": "UKE9988776"},
						{"Name": "PhoneNumber", "Value": "254712345678"}
					]
				}
			}
		}
	}`)

	// 1. Disallowed IP must return 403 Forbidden
	reqBadIP := httptest.NewRequest(http.MethodPost, "/webhooks/daraja/stk", bytes.NewReader(stkBody))
	reqBadIP.RemoteAddr = "8.8.8.8:443"
	reqBadIP.Header.Set("X-Daraja-Signature", signHMAC(secret, stkBody))
	recBadIP := httptest.NewRecorder()
	wh.HandleSTKCallback(recBadIP, reqBadIP)
	if recBadIP.Code != http.StatusForbidden {
		t.Fatalf("expected 403 for disallowed IP, got %d", recBadIP.Code)
	}

	// 2. Invalid HMAC signature must return 401 Unauthorized
	reqBadSig := httptest.NewRequest(http.MethodPost, "/webhooks/daraja/stk", bytes.NewReader(stkBody))
	reqBadSig.RemoteAddr = "196.201.214.10:443"
	reqBadSig.Header.Set("X-Daraja-Signature", "deadbeef")
	recBadSig := httptest.NewRecorder()
	wh.HandleSTKCallback(recBadSig, reqBadSig)
	if recBadSig.Code != http.StatusUnauthorized {
		t.Fatalf("expected 401 for bad signature, got %d", recBadSig.Code)
	}

	// 3. Valid callback + duplicate concurrent replays must publish ONLY ONCE to Kafka
	var wg sync.WaitGroup
	for i := 0; i < 8; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			req := httptest.NewRequest(http.MethodPost, "/webhooks/daraja/stk", bytes.NewReader(stkBody))
			req.RemoteAddr = "196.201.214.10:443"
			req.Header.Set("X-Daraja-Signature", signHMAC(secret, stkBody))
			rec := httptest.NewRecorder()
			wh.HandleSTKCallback(rec, req)
			if rec.Code != http.StatusOK && rec.Code != http.StatusAccepted {
				t.Errorf("unexpected status %d", rec.Code)
			}
		}()
	}
	wg.Wait()

	msgs := broker.Messages(kafka.TopicDarajaB2CLocked)
	if len(msgs) != 1 {
		t.Fatalf("expected exactly 1 Kafka lock event under 8 duplicate callbacks, got %d", len(msgs))
	}
	var lockEvt daraja.DarajaLockEvent
	if err := json.Unmarshal(msgs[0].Payload, &lockEvt); err != nil {
		t.Fatalf("unmarshal event: %v", err)
	}
	if lockEvt.AmountCents != 15000 || lockEvt.TransactionID != "UKE9988776" {
		t.Fatalf("unexpected lock event: %+v", lockEvt)
	}

	// 4. Conflicting payload on same CheckoutRequestID returns 409 Conflict
	tamperedBody := bytes.ReplaceAll(stkBody, []byte(`"150.00"`), []byte(`"999.00"`))
	reqConflict := httptest.NewRequest(http.MethodPost, "/webhooks/daraja/stk", bytes.NewReader(tamperedBody))
	reqConflict.RemoteAddr = "196.201.214.10:443"
	reqConflict.Header.Set("X-Daraja-Signature", signHMAC(secret, tamperedBody))
	recConflict := httptest.NewRecorder()
	wh.HandleSTKCallback(recConflict, reqConflict)
	if recConflict.Code != http.StatusConflict {
		t.Fatalf("expected 409 Conflict for altered duplicate key, got %d", recConflict.Code)
	}

	// 5. Buy Goods Till confirmation
	bgBody := []byte(`{"TransactionType":"Pay Bill","TransID":"BG554433","TransAmount":"320.50","BillRefNumber":"DUKA-09","MSISDN":"254700112233"}`)
	reqBG := httptest.NewRequest(http.MethodPost, "/webhooks/daraja/buygoods", bytes.NewReader(bgBody))
	reqBG.RemoteAddr = "127.0.0.1:50000"
	reqBG.Header.Set("X-Daraja-Signature", signHMAC(secret, bgBody))
	recBG := httptest.NewRecorder()
	wh.HandleBuyGoodsConfirmation(recBG, reqBG)
	if recBG.Code != http.StatusOK {
		t.Fatalf("BuyGoods failed: %d", recBG.Code)
	}
	msgs = broker.Messages(kafka.TopicDarajaB2CLocked)
	if len(msgs) != 2 {
		t.Fatalf("expected 2 lock events after BuyGoods, got %d", len(msgs))
	}
}

func TestDarajaClientTimeoutsCircuitBreakerB2BAndRatiba(t *testing.T) {
	var b2bHits atomic.Int32
	var failMode atomic.Bool
	failMode.Store(true)

	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/oauth/v1/generate":
			_, _ = w.Write([]byte(`{"access_token":"tok-test","expires_in":"3599"}`))
		case "/mpesa/b2b/v1/paymentrequest":
			hit := b2bHits.Add(1)
			if failMode.Load() {
				if hit == 1 {
					// Simulate upstream timeout on first attempt
					time.Sleep(120 * time.Millisecond)
					return
				}
				http.Error(w, "upstream 503", http.StatusServiceUnavailable)
				return
			}
			_, _ = w.Write([]byte(`{"ConversationID":"CONV-1","OriginatorConversationID":"ORIG-1","ResponseCode":"0","ResponseDescription":"Success"}`))
		case "/standingorder/v1/create":
			_, _ = w.Write([]byte(`{"ConversationID":"RATIBA-2100","ResponseCode":"0"}`))
		default:
			http.NotFound(w, r)
		}
	}))
	defer srv.Close()

	idem := resilience.NewMemoryIdempotencyStore()
	client := daraja.NewClient(daraja.Config{
		BaseURL:          srv.URL,
		ConsumerKey:      "key",
		ConsumerSecret:   "sec",
		ShortCode:        "600999",
		CallbackBaseURL:  "https://api.shopy.co.ke",
		VerifiedPaybills: map[string]bool{"522522": true},
		HTTPClient:       &http.Client{Timeout: 60 * time.Millisecond},
	}, idem)

	ctx := context.Background()

	// 1. Unverified producer paybill rejected upfront (zero cash loan safeguard)
	_, err := client.ExecuteB2BProducerSettlement(ctx, daraja.B2BSettlementRequest{
		IdempotencyKey:  "b2b-unverified",
		ProducerPaybill: "999999",
		AmountCents:     500000,
	})
	if !errors.Is(err, daraja.ErrProducerUnverified) {
		t.Fatalf("expected ErrProducerUnverified, got %v", err)
	}

	// 2. Timeout + 503 trips retries & circuit breaker
	_, err = client.ExecuteB2BProducerSettlement(ctx, daraja.B2BSettlementRequest{
		IdempotencyKey:  "b2b-retry-1",
		ProducerPaybill: "522522",
		AmountCents:     350000,
	})
	if err == nil {
		t.Fatalf("expected error while upstream failing/timing out")
	}

	// Wait for circuit breaker HalfOpen cooldown (50ms..200ms) and recover
	failMode.Store(false)
	time.Sleep(250 * time.Millisecond)

	resp1, err := client.ExecuteB2BProducerSettlement(ctx, daraja.B2BSettlementRequest{
		IdempotencyKey:  "b2b-ok-1",
		ProducerPaybill: "522522",
		AmountCents:     350000,
	})
	if err != nil || resp1.ConversationID != "CONV-1" {
		t.Fatalf("expected recovery after cooldown, got resp=%+v err=%v", resp1, err)
	}
	hitsBeforeReplay := b2bHits.Load()

	// Duplicate B2B disbursement with same idempotency key MUST NOT hit Daraja API again
	resp2, err := client.ExecuteB2BProducerSettlement(ctx, daraja.B2BSettlementRequest{
		IdempotencyKey:  "b2b-ok-1",
		ProducerPaybill: "522522",
		AmountCents:     350000,
	})
	if err != nil || resp2.ConversationID != "CONV-1" {
		t.Fatalf("expected cached B2B response, got %+v err=%v", resp2, err)
	}
	if b2bHits.Load() != hitsBeforeReplay {
		t.Fatalf("duplicate B2B call hit upstream API!")
	}

	// 3. M-PESA Ratiba enforces 21:00 EAT
	if _, err := client.ScheduleRatiba2100EAT(ctx, daraja.RatibaScheduleRequest{
		IdempotencyKey:  "rat-bad",
		RetailerMSISDN:  "254711000111",
		AmountCents:     40000,
		CreditMandateID: "MANDATE-1",
		ExecutionHour:   14,
	}); !errors.Is(err, daraja.ErrRatibaInvalidHour) {
		t.Fatalf("expected ErrRatibaInvalidHour, got %v", err)
	}

	ratResp, err := client.ScheduleRatiba2100EAT(ctx, daraja.RatibaScheduleRequest{
		IdempotencyKey:  "rat-ok",
		RetailerMSISDN:  "254711000111",
		StandingName:    "SHOPY Credit Sweep",
		AmountCents:     40000,
		CreditMandateID: "MANDATE-1",
		ExecutionHour:   21,
	})
	if err != nil || ratResp.ConversationID != "RATIBA-2100" {
		t.Fatalf("expected Ratiba 21:00 EAT success, got %+v err=%v", ratResp, err)
	}
}

func TestETIMSFormattingTOTAndKafkaDLQRouting(t *testing.T) {
	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	broker := kafka.NewMemoryBroker()

	// Mock failing eTIMS server to verify retry exhaustion -> Kafka DLQ routing
	failSrv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		http.Error(w, "KRA gateway down", http.StatusBadGateway)
	}))
	defer failSrv.Close()

	adapter := etims.NewAdapter(failSrv.URL, priv, broker, failSrv.Client())
	inv, err := adapter.FormatAndSignInvoice("P051234567A", "SCU-01", "INV-2026-0001", []etims.LineItem{
		{SKUCode: "SKU-UNGA-2KG", ItemName: "Maize Meal 2kg", QtyUnits: 2, UnitPriceCents: 18000},
		{SKUCode: "SKU-KADOGO-50", ItemName: "Cooking Oil Kadogo", QtyUnits: 1, UnitPriceCents: 5000},
	})
	if err != nil {
		t.Fatalf("FormatAndSignInvoice: %v", err)
	}
	if inv.TotalCents != 41000 || inv.TotProvision150 != 615 {
		t.Fatalf("unexpected totals: total=%d tot=%d", inv.TotalCents, inv.TotProvision150)
	}
	digestBytes, _ := hex.DecodeString(inv.PayloadSHA256)
	sigBytes, _ := hex.DecodeString(inv.Ed25519SigHex)
	if !ed25519.Verify(pub, digestBytes, sigBytes) {
		t.Fatalf("eTIMS Ed25519 signature verification failed")
	}

	err = adapter.SubmitAsync(context.Background(), inv)
	if err == nil {
		t.Fatalf("expected error from failing eTIMS server")
	}

	dlqMsgs := broker.Messages(kafka.TopicETIMSInvoices + ".dlq")
	if len(dlqMsgs) != 1 {
		t.Fatalf("expected 1 message in eTIMS DLQ, got %d", len(dlqMsgs))
	}
	if dlqMsgs[0].Headers["X-DLQ-Origin-Topic"] != kafka.TopicETIMSInvoices ||
		dlqMsgs[0].Headers["X-DLQ-Attempts"] != "3" {
		t.Fatalf("unexpected DLQ headers: %+v", dlqMsgs[0].Headers)
	}

	totSummary, err := etims.BuildMonthlyTOTSummary("duka-1", "P051234567A", "202612", 1_000_000, 42)
	if err != nil || totSummary.TotLiability150 != 15_000 {
		t.Fatalf("unexpected TOT summary: %+v err=%v", totSummary, err)
	}
}

func TestAfricasTalkingUSSDNavigationAndSMS(t *testing.T) {
	broker := kafka.NewMemoryBroker()
	profiles := africastalking.NewMemoryProfileStore()
	profiles.Put(&africastalking.ConsumerProfile{
		MSISDN:            "+254712345678",
		SavedPlusCode:     "6GCRQVPQ+9R",
		DeniBalanceCents:  35000,
		ActiveOrderCode:   "ORD-901",
		ActiveDeliveryOTP: "4821",
		QuickItems: []africastalking.QuickReorderItem{
			{SKUCode: "SKU-KADOGO-150", Label: "Unga 2kg", PriceCents: 15000},
			{SKUCode: "SKU-PACK-300", Label: "Rice 5kg", PriceCents: 65000},
		},
	})
	handler := africastalking.NewUSSDHandler(profiles, broker)

	runStep := func(sessionID, text string) string {
		form := url.Values{}
		form.Set("sessionId", sessionID)
		form.Set("phoneNumber", "+254712345678")
		form.Set("text", text)
		req := httptest.NewRequest(http.MethodPost, "/webhooks/ussd", strings.NewReader(form.Encode()))
		req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusOK {
			t.Fatalf("USSD HTTP %d", rec.Code)
		}
		return rec.Body.String()
	}

	if r0 := runStep("sess-1", ""); !strings.HasPrefix(r0, "CON SHOPY Kenya") {
		t.Fatalf("unexpected root USSD menu: %s", r0)
	}
	if r1 := runStep("sess-1", "1"); !strings.Contains(r1, "6GCRQVPQ+9R") || !strings.Contains(r1, "[Mtaa Wave]") {
		t.Fatalf("expected Plus Code + Mtaa Wave label, got: %s", r1)
	}
	if r11 := runStep("sess-1", "1*1"); !strings.Contains(r11, "30-min Mtaa Wave loop") {
		t.Fatalf("expected Mtaa Wave confirmation, got: %s", r11)
	}
	if len(broker.Messages(kafka.TopicUSSDSales)) != 1 {
		t.Fatalf("expected 1 USSD order event")
	}
	if r2 := runStep("sess-1", "2"); !strings.Contains(r2, "KES 350.00") {
		t.Fatalf("expected Deni KES 350.00, got: %s", r2)
	}
	if r3 := runStep("sess-1", "3"); !strings.Contains(r3, "4821") {
		t.Fatalf("expected OTP 4821, got: %s", r3)
	}
	if r4 := runStep("sess-1", "4"); !strings.Contains(r4, "SHOPY Mtaa") {
		t.Fatalf("expected Kiswahili toggle, got: %s", r4)
	}

	// SMS Deni reminder & OTP dispatch
	var smsPayloads []string
	atSrv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		buf := make([]byte, 1024)
		n, _ := r.Body.Read(buf)
		smsPayloads = append(smsPayloads, string(buf[:n]))
		_, _ = w.Write([]byte(`{"SMSMessageData":{"Message":"Sent"}}`))
	}))
	defer atSrv.Close()

	sms := africastalking.NewSMSClient(atSrv.URL, "shopy", "test-key", atSrv.Client())
	if err := sms.SendDeniReminder(context.Background(), "+254712345678", "Mama Njeri Duka", 35000, true); err != nil {
		t.Fatalf("SendDeniReminder: %v", err)
	}
	if err := sms.SendDeliveryOTP(context.Background(), "+254712345678", "ORD-901", "4821"); err != nil {
		t.Fatalf("SendDeliveryOTP: %v", err)
	}
	if len(smsPayloads) != 2 {
		t.Fatalf("expected 2 SMS requests, got %d", len(smsPayloads))
	}
}

func TestWhatsAppWebhookAndGRPCZeroTrustAuth(t *testing.T) {
	broker := kafka.NewMemoryBroker()
	idem := resilience.NewMemoryIdempotencyStore()
	appSecret := []byte("wa-meta-app-secret")

	wa := whatsapp.NewWebhookHandler("verify-shopy", appSecret, []whatsapp.CatalogEntry{
		{SKUCode: "SKU-SUGAR-1KG", Title: "Sugar 1kg", DukaPriceCents: 18500, NonBindingRRPCents: 19500},
	}, idem, broker)

	// 1. GET challenge
	reqGet := httptest.NewRequest(http.MethodGet, "/webhooks/whatsapp?hub.mode=subscribe&hub.verify_token=verify-shopy&hub.challenge=991122", nil)
	recGet := httptest.NewRecorder()
	wa.ServeHTTP(recGet, reqGet)
	if recGet.Code != http.StatusOK || recGet.Body.String() != "991122" {
		t.Fatalf("WA challenge failed: %d %s", recGet.Code, recGet.Body.String())
	}

	// 2. Interactive Mtaa Wave order + photo-verified dispute intake
	postBody := []byte(`{
		"entry": [{
			"changes": [{
				"value": {
					"messages": [
						{
							"id": "wamid.1",
							"from": "254712345678",
							"type": "interactive",
							"interactive": {"type": "list_reply", "list_reply": {"id": "SKU-SUGAR-1KG", "title": "Sugar 1kg"}}
						},
						{
							"id": "wamid.2",
							"from": "254712345678",
							"type": "image",
							"image": {"id": "media-88", "sha256": "abc123", "caption": "Expired seal"}
						}
					]
				}
			}]
		}]
	}`)
	reqPost := httptest.NewRequest(http.MethodPost, "/webhooks/whatsapp", bytes.NewReader(postBody))
	reqPost.Header.Set("X-Hub-Signature-256", "sha256="+signHMAC(appSecret, postBody))
	recPost := httptest.NewRecorder()
	wa.ServeHTTP(recPost, reqPost)
	if recPost.Code != http.StatusOK {
		t.Fatalf("WA post failed: %d", recPost.Code)
	}
	if len(broker.Messages(kafka.TopicWhatsAppOrders)) != 1 || len(broker.Messages(kafka.TopicDisputesIntake)) != 1 {
		t.Fatalf("expected 1 WA order + 1 dispute intake event")
	}

	// 3. Zero-Trust Ed25519 Service Headers + Live gRPC Unary Call
	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	trusted := map[string]ed25519.PublicKey{"routing-engine": pub}

	// HTTP Ed25519 header verification + replay expiry rejection
	httpReq := httptest.NewRequest(http.MethodPost, "/internal/payout", bytes.NewReader([]byte(`{}`)))
	now := time.Now().UTC()
	if err := resilience.SignServiceHeaders(httpReq, "routing-engine", priv, []byte(`{}`), now); err != nil {
		t.Fatal(err)
	}
	if svc, err := resilience.VerifyServiceHeaders(httpReq.Header, http.MethodPost, "/internal/payout", []byte(`{}`), trusted, now); err != nil || svc != "routing-engine" {
		t.Fatalf("VerifyServiceHeaders failed: %v", err)
	}
	if _, err := resilience.VerifyServiceHeaders(httpReq.Header, http.MethodPost, "/internal/payout", []byte(`{}`), trusted, now.Add(120*time.Second)); err == nil {
		t.Fatalf("expected expired replay rejection beyond 60s")
	}

	// Live gRPC server over loopback with Ed25519 auth interceptor
	darajaSrv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/oauth/v1/generate":
			_, _ = w.Write([]byte(`{"access_token":"t","expires_in":"3600"}`))
		case "/mpesa/stkpush/v1/processrequest":
			_, _ = w.Write([]byte(`{"MerchantRequestID":"M1","CheckoutRequestID":"C1","ResponseCode":"0"}`))
		}
	}))
	defer darajaSrv.Close()

	dc := daraja.NewClient(daraja.Config{BaseURL: darajaSrv.URL, ShortCode: "174379", HTTPClient: darajaSrv.Client()}, idem)
	sc := africastalking.NewSMSClient(darajaSrv.URL, "shopy", "k", darajaSrv.Client())

	lis, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	gs := grpc.NewServer(grpc.UnaryInterceptor(grpcserver.Ed25519AuthUnaryInterceptor(trusted)))
	grpcserver.RegisterGatewayService(gs, grpcserver.NewServerImpl(dc, sc))
	go func() { _ = gs.Serve(lis) }()
	defer gs.Stop()

	conn, err := grpc.NewClient(
		lis.Addr().String(),
		grpc.WithTransportCredentials(insecure.NewCredentials()),
		grpc.WithDefaultCallOptions(grpc.CallContentSubtype(grpcserver.JSONCodecName)),
	)
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()

	method := "/shopy.gateway.v1.GatewayService/InitiateSTKPush"
	stkReq := &daraja.STKPushRequest{
		IdempotencyKey:   "grpc-stk-1",
		PhoneNumber:      "254712345678",
		AmountCents:      25000,
		AccountReference: "ORD-1",
		TransactionDesc:  "Duka Order",
	}

	// Unauthenticated call must fail
	var stkOut daraja.STKPushResponse
	if err := conn.Invoke(context.Background(), method, stkReq, &stkOut); err == nil {
		t.Fatalf("expected unauthenticated gRPC call to fail")
	}

	// Authenticated call succeeds
	authCtx := grpcserver.AttachGRPCServiceAuth(context.Background(), "routing-engine", method, priv)
	if err := conn.Invoke(authCtx, method, stkReq, &stkOut); err != nil {
		t.Fatalf("authenticated gRPC call failed: %v", err)
	}
	if stkOut.CheckoutRequestID != "C1" {
		t.Fatalf("unexpected gRPC response: %+v", stkOut)
	}
}
