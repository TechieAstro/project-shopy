package daraja

import (
	"encoding/json"
	"io"
	"net"
	"net/http"
	"strings"

	"github.com/project-shopy/gateway_integrations/internal/kafka"
	"github.com/project-shopy/gateway_integrations/internal/resilience"
)

type WebhookHandler struct {
	webhookSecret []byte
	allowedNets   []*net.IPNet
	idem          resilience.IdempotencyStore
	producer      kafka.EventProducer
}

func NewWebhookHandler(
	webhookSecret []byte,
	allowedCIDRs []string,
	idem resilience.IdempotencyStore,
	producer kafka.EventProducer,
) (*WebhookHandler, error) {
	nets := make([]*net.IPNet, 0, len(allowedCIDRs))
	for _, cidr := range allowedCIDRs {
		_, ipNet, err := net.ParseCIDR(strings.TrimSpace(cidr))
		if err != nil {
			return nil, err
		}
		nets = append(nets, ipNet)
	}
	return &WebhookHandler{
		webhookSecret: webhookSecret,
		allowedNets:   nets,
		idem:          idem,
		producer:      producer,
	}, nil
}

func (h *WebhookHandler) isAllowedIP(r *http.Request) bool {
	if len(h.allowedNets) == 0 {
		return true
	}
	host := r.RemoteAddr
	if hPart, _, err := net.SplitHostPort(r.RemoteAddr); err == nil {
		host = hPart
	}
	ip := net.ParseIP(host)
	if ip == nil {
		return false
	}
	for _, ipNet := range h.allowedNets {
		if ipNet.Contains(ip) {
			return true
		}
	}
	return false
}

type STKCallbackPayload struct {
	Body struct {
		StkCallback struct {
			MerchantRequestID string `json:"MerchantRequestID"`
			CheckoutRequestID string `json:"CheckoutRequestID"`
			ResultCode        int    `json:"ResultCode"`
			ResultDesc        string `json:"ResultDesc"`
			CallbackMetadata  struct {
				Item []struct {
					Name  string          `json:"Name"`
					Value json.RawMessage `json:"Value"`
				} `json:"Item"`
			} `json:"CallbackMetadata"`
		} `json:"stkCallback"`
	} `json:"Body"`
}

type BuyGoodsConfirmation struct {
	TransactionType   string `json:"TransactionType"`
	TransID           string `json:"TransID"`
	TransTime         string `json:"TransTime"`
	TransAmount       string `json:"TransAmount"`
	BusinessShortCode string `json:"BusinessShortCode"`
	BillRefNumber     string `json:"BillRefNumber"`
	MSISDN            string `json:"MSISDN"`
}

type DarajaLockEvent struct {
	Source         string              `json:"source"`
	TransactionID  string              `json:"transaction_id"`
	CheckoutID     string              `json:"checkout_id,omitempty"`
	AccountRef     string              `json:"account_ref"`
	AmountCents    resilience.KesCents `json:"amount_cents"`
	MSISDN         string              `json:"msisdn,omitempty"`
}

func (h *WebhookHandler) verifyAndRead(w http.ResponseWriter, r *http.Request) ([]byte, bool) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return nil, false
	}
	if !h.isAllowedIP(r) {
		http.Error(w, "forbidden source IP", http.StatusForbidden)
		return nil, false
	}
	body, err := io.ReadAll(io.LimitReader(r.Body, 1<<20))
	if err != nil {
		http.Error(w, "bad body", http.StatusBadRequest)
		return nil, false
	}
	if len(h.webhookSecret) > 0 {
		sig := r.Header.Get("X-Daraja-Signature")
		if err := resilience.VerifyHMACSHA256Hex(h.webhookSecret, body, sig); err != nil {
			http.Error(w, "invalid signature", http.StatusUnauthorized)
			return nil, false
		}
	}
	return body, true
}

func (h *WebhookHandler) HandleSTKCallback(w http.ResponseWriter, r *http.Request) {
	body, ok := h.verifyAndRead(w, r)
	if !ok {
		return
	}

	var cb STKCallbackPayload
	if err := json.Unmarshal(body, &cb); err != nil || cb.Body.StkCallback.CheckoutRequestID == "" {
		http.Error(w, "invalid STK callback JSON", http.StatusBadRequest)
		return
	}
	stk := cb.Body.StkCallback
	idemKey := "daraja_stk:" + stk.CheckoutRequestID

	if rec, exists, err := h.idem.CheckOrReserve(r.Context(), idemKey, body); err != nil {
		http.Error(w, err.Error(), http.StatusConflict)
		return
	} else if exists {
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(rec.StatusCode)
		_, _ = w.Write(rec.ResponseBody)
		return
	}

	if stk.ResultCode != 0 {
		ack := []byte(`{"ResultCode":0,"ResultDesc":"Failed STK acknowledged"}`)
		_ = h.idem.Commit(r.Context(), idemKey, body, http.StatusOK, ack)
		w.Header().Set("Content-Type", "application/json")
		_, _ = w.Write(ack)
		return
	}

	var amountStr, receipt, phone string
	for _, it := range stk.CallbackMetadata.Item {
		rawVal := strings.Trim(string(it.Value), `"`)
		switch it.Name {
		case "Amount":
			amountStr = rawVal
		case "MpesaReceiptNumber":
			receipt = rawVal
		case "PhoneNumber":
			phone = rawVal
		}
	}

	cents, err := resilience.ParseDarajaAmountToCents(amountStr)
	if err != nil || receipt == "" {
		_ = h.idem.Release(r.Context(), idemKey)
		http.Error(w, "invalid STK metadata amount or receipt", http.StatusBadRequest)
		return
	}

	evtBytes, _ := json.Marshal(DarajaLockEvent{
		Source:        "STK_PUSH",
		TransactionID: receipt,
		CheckoutID:    stk.CheckoutRequestID,
		AccountRef:    stk.MerchantRequestID,
		AmountCents:   cents,
		MSISDN:        phone,
	})
	if err := h.producer.Publish(r.Context(), kafka.EventMessage{
		Topic:          kafka.TopicDarajaB2CLocked,
		Key:            receipt,
		IdempotencyKey: idemKey,
		Payload:        evtBytes,
	}); err != nil {
		_ = h.idem.Release(r.Context(), idemKey)
		http.Error(w, "event bus unavailable", http.StatusServiceUnavailable)
		return
	}

	ack := []byte(`{"ResultCode":0,"ResultDesc":"Accepted"}`)
	_ = h.idem.Commit(r.Context(), idemKey, body, http.StatusOK, ack)
	w.Header().Set("Content-Type", "application/json")
	_, _ = w.Write(ack)
}

func (h *WebhookHandler) HandleBuyGoodsConfirmation(w http.ResponseWriter, r *http.Request) {
	body, ok := h.verifyAndRead(w, r)
	if !ok {
		return
	}

	var bg BuyGoodsConfirmation
	if err := json.Unmarshal(body, &bg); err != nil || bg.TransID == "" {
		http.Error(w, "invalid Buy Goods payload", http.StatusBadRequest)
		return
	}
	idemKey := "daraja_bg:" + bg.TransID
	if rec, exists, err := h.idem.CheckOrReserve(r.Context(), idemKey, body); err != nil {
		http.Error(w, err.Error(), http.StatusConflict)
		return
	} else if exists {
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(rec.StatusCode)
		_, _ = w.Write(rec.ResponseBody)
		return
	}

	cents, err := resilience.ParseDarajaAmountToCents(bg.TransAmount)
	if err != nil || cents <= 0 {
		_ = h.idem.Release(r.Context(), idemKey)
		http.Error(w, "invalid TransAmount", http.StatusBadRequest)
		return
	}

	evtBytes, _ := json.Marshal(DarajaLockEvent{
		Source:        "BUY_GOODS_TILL",
		TransactionID: bg.TransID,
		AccountRef:    bg.BillRefNumber,
		AmountCents:   cents,
		MSISDN:        bg.MSISDN,
	})
	if err := h.producer.Publish(r.Context(), kafka.EventMessage{
		Topic:          kafka.TopicDarajaB2CLocked,
		Key:            bg.TransID,
		IdempotencyKey: idemKey,
		Payload:        evtBytes,
	}); err != nil {
		_ = h.idem.Release(r.Context(), idemKey)
		http.Error(w, "event bus unavailable", http.StatusServiceUnavailable)
		return
	}

	ack := []byte(`{"ResultCode":0,"ResultDesc":"Confirmed"}`)
	_ = h.idem.Commit(r.Context(), idemKey, body, http.StatusOK, ack)
	w.Header().Set("Content-Type", "application/json")
	_, _ = w.Write(ack)
}
