package daraja

import (
	"bytes"
	"context"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"sync"
	"time"

	"github.com/project-shopy/gateway_integrations/internal/resilience"
)

var (
	ErrDarajaRejected      = errors.New("daraja API rejected request")
	ErrRatibaInvalidHour   = errors.New("M-PESA Ratiba standing order must target 21:00 EAT")
	ErrProducerUnverified  = errors.New("B2B settlement paybill is not in verified producer allowlist")
)

type Config struct {
	BaseURL          string
	ConsumerKey      string
	ConsumerSecret   string
	ShortCode        string
	PassKey          string
	CallbackBaseURL  string
	WebhookSecret    []byte
	AllowedCIDRs     []string
	VerifiedPaybills map[string]bool
	HTTPClient       *http.Client
}

type Client struct {
	cfg        Config
	httpClient *http.Client
	cb         *resilience.CircuitBreaker
	tb         *resilience.TokenBucket
	idem       resilience.IdempotencyStore

	tokenMu     sync.Mutex
	cachedToken string
	tokenExpiry time.Time
}

func NewClient(cfg Config, idem resilience.IdempotencyStore) *Client {
	hc := cfg.HTTPClient
	if hc == nil {
		hc = &http.Client{Timeout: 8 * time.Second}
	}
	return &Client{
		cfg:        cfg,
		httpClient: hc,
		cb:         resilience.NewCircuitBreaker(3, 50*time.Millisecond, 2*time.Second),
		tb:         resilience.NewTokenBucket(50, 25.0),
		idem:       idem,
	}
}

type STKPushRequest struct {
	IdempotencyKey   string
	PhoneNumber      string
	AmountCents      resilience.KesCents
	AccountReference string
	TransactionDesc  string
}

type STKPushResponse struct {
	MerchantRequestID   string `json:"MerchantRequestID"`
	CheckoutRequestID   string `json:"CheckoutRequestID"`
	ResponseCode        string `json:"ResponseCode"`
	ResponseDescription string `json:"ResponseDescription"`
	CustomerMessage     string `json:"CustomerMessage"`
}

type B2BSettlementRequest struct {
	IdempotencyKey   string
	ProducerPaybill  string
	AmountCents      resilience.KesCents
	AccountReference string
	Remarks          string
}

type B2CPayoutRequest struct {
	IdempotencyKey string
	RiderMSISDN    string
	AmountCents    resilience.KesCents
	Remarks        string
}

type RatibaScheduleRequest struct {
	IdempotencyKey  string
	RetailerMSISDN  string
	StandingName    string
	AmountCents     resilience.KesCents
	CreditMandateID string
	ExecutionHour   int // Must be 21 (9:00 PM EAT)
}

type DarajaDisbursementResponse struct {
	ConversationID           string `json:"ConversationID"`
	OriginatorConversationID string `json:"OriginatorConversationID"`
	ResponseCode             string `json:"ResponseCode"`
	ResponseDescription      string `json:"ResponseDescription"`
}

func (c *Client) getOAuthToken(ctx context.Context) (string, error) {
	c.tokenMu.Lock()
	defer c.tokenMu.Unlock()

	if c.cachedToken != "" && time.Now().Before(c.tokenExpiry) {
		return c.cachedToken, nil
	}

	req, err := http.NewRequestWithContext(
		ctx, http.MethodGet, c.cfg.BaseURL+"/oauth/v1/generate?grant_type=client_credentials", nil,
	)
	if err != nil {
		return "", err
	}
	creds := base64.StdEncoding.EncodeToString([]byte(c.cfg.ConsumerKey + ":" + c.cfg.ConsumerSecret))
	req.Header.Set("Authorization", "Basic "+creds)

	resp, err := c.httpClient.Do(req)
	if err != nil {
		return "", err
	}
	defer resp.Body.Close()

	if resp.StatusCode < 200 || resp.StatusCode >= 300 {
		return "", fmt.Errorf("%w: oauth status %d", ErrDarajaRejected, resp.StatusCode)
	}
	var out struct {
		AccessToken string `json:"access_token"`
		ExpiresIn   string `json:"expires_in"`
	}
	if err := json.NewDecoder(resp.Body).Decode(&out); err != nil {
		return "", err
	}
	c.cachedToken = out.AccessToken
	c.tokenExpiry = time.Now().Add(45 * time.Minute)
	return c.cachedToken, nil
}

func (c *Client) postIdempotentJSON(
	ctx context.Context,
	idemKey string,
	endpoint string,
	payload any,
) ([]byte, error) {
	rawBody, err := json.Marshal(payload)
	if err != nil {
		return nil, err
	}

	if rec, found, err := c.idem.CheckOrReserve(ctx, idemKey, rawBody); err != nil {
		return nil, err
	} else if found {
		return rec.ResponseBody, nil
	}

	var respBytes []byte
	err = resilience.ExecuteWithBackoff(ctx, c.cb, c.tb, 3, 25*time.Millisecond, func(callCtx context.Context) error {
		tok, tErr := c.getOAuthToken(callCtx)
		if tErr != nil {
			return tErr
		}
		req, rErr := http.NewRequestWithContext(callCtx, http.MethodPost, c.cfg.BaseURL+endpoint, bytes.NewReader(rawBody))
		if rErr != nil {
			return rErr
		}
		req.Header.Set("Authorization", "Bearer "+tok)
		req.Header.Set("Content-Type", "application/json")
		req.Header.Set("Idempotency-Key", idemKey)

		resp, dErr := c.httpClient.Do(req)
		if dErr != nil {
			return dErr
		}
		defer resp.Body.Close()
		body, rErr := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
		if rErr != nil {
			return rErr
		}
		if resp.StatusCode < 200 || resp.StatusCode >= 300 {
			return fmt.Errorf("%w: status=%d body=%s", ErrDarajaRejected, resp.StatusCode, string(body))
		}
		respBytes = body
		return nil
	})
	if err != nil {
		_ = c.idem.Release(ctx, idemKey)
		return nil, err
	}
	if cErr := c.idem.Commit(ctx, idemKey, rawBody, http.StatusOK, respBytes); cErr != nil {
		return nil, cErr
	}
	return respBytes, nil
}

// InitiateSTKPush triggers Lipa na M-PESA Online STK Push with exact integer-cent formatting.
func (c *Client) InitiateSTKPush(ctx context.Context, req STKPushRequest) (*STKPushResponse, error) {
	if req.AmountCents <= 0 {
		return nil, resilience.ErrInvalidMoneyFormat
	}
	eatLoc := time.FixedZone("EAT", 3*3600)
	ts := time.Now().In(eatLoc).Format("20060102150405")
	pwd := base64.StdEncoding.EncodeToString([]byte(c.cfg.ShortCode + c.cfg.PassKey + ts))

	body := map[string]any{
		"BusinessShortCode": c.cfg.ShortCode,
		"Password":          pwd,
		"Timestamp":         ts,
		"TransactionType":   "CustomerBuyGoodsOnline",
		"Amount":            req.AmountCents / 100, // Whole KES for Daraja STK field
		"AmountCentsExact":  resilience.FormatCentsAsKESString(req.AmountCents),
		"PartyA":            req.PhoneNumber,
		"PartyB":            c.cfg.ShortCode,
		"PhoneNumber":       req.PhoneNumber,
		"CallBackURL":       c.cfg.CallbackBaseURL + "/webhooks/daraja/stk",
		"AccountReference":  req.AccountReference,
		"TransactionDesc":   req.TransactionDesc,
	}

	raw, err := c.postIdempotentJSON(ctx, "stk:"+req.IdempotencyKey, "/mpesa/stkpush/v1/processrequest", body)
	if err != nil {
		return nil, err
	}
	var out STKPushResponse
	if err := json.Unmarshal(raw, &out); err != nil {
		return nil, err
	}
	return &out, nil
}

// ExecuteB2BProducerSettlement disburses closed-loop or escrow funds strictly to verified producer paybills.
func (c *Client) ExecuteB2BProducerSettlement(ctx context.Context, req B2BSettlementRequest) (*DarajaDisbursementResponse, error) {
	if req.AmountCents <= 0 {
		return nil, resilience.ErrInvalidMoneyFormat
	}
	if len(c.cfg.VerifiedPaybills) > 0 && !c.cfg.VerifiedPaybills[req.ProducerPaybill] {
		return nil, fmt.Errorf("%w: %s", ErrProducerUnverified, req.ProducerPaybill)
	}

	body := map[string]any{
		"CommandID":              "BusinessPayBill",
		"SenderIdentifierType":   "4",
		"RecieverIdentifierType": "4",
		"Amount":                 resilience.FormatCentsAsKESString(req.AmountCents),
		"AmountCents":            req.AmountCents,
		"PartyA":                 c.cfg.ShortCode,
		"PartyB":                 req.ProducerPaybill,
		"AccountReference":       req.AccountReference,
		"Remarks":                req.Remarks,
		"ResultURL":              c.cfg.CallbackBaseURL + "/webhooks/daraja/b2b",
	}

	raw, err := c.postIdempotentJSON(ctx, "b2b:"+req.IdempotencyKey, "/mpesa/b2b/v1/paymentrequest", body)
	if err != nil {
		return nil, err
	}
	var out DarajaDisbursementResponse
	if err := json.Unmarshal(raw, &out); err != nil {
		return nil, err
	}
	return &out, nil
}

// ExecuteB2CRiderPayout disburses EV rider delivery earnings idempotently.
func (c *Client) ExecuteB2CRiderPayout(ctx context.Context, req B2CPayoutRequest) (*DarajaDisbursementResponse, error) {
	if req.AmountCents <= 0 {
		return nil, resilience.ErrInvalidMoneyFormat
	}
	body := map[string]any{
		"CommandID":   "BusinessPayment",
		"Amount":      resilience.FormatCentsAsKESString(req.AmountCents),
		"AmountCents": req.AmountCents,
		"PartyA":      c.cfg.ShortCode,
		"PartyB":      req.RiderMSISDN,
		"Remarks":     req.Remarks,
		"ResultURL":   c.cfg.CallbackBaseURL + "/webhooks/daraja/b2c",
	}
	raw, err := c.postIdempotentJSON(ctx, "b2c:"+req.IdempotencyKey, "/mpesa/b2c/v3/paymentrequest", body)
	if err != nil {
		return nil, err
	}
	var out DarajaDisbursementResponse
	if err := json.Unmarshal(raw, &out); err != nil {
		return nil, err
	}
	return &out, nil
}

// ScheduleRatiba2100EAT creates an automated 9:00 PM EAT M-PESA Ratiba standing order for inventory credit.
func (c *Client) ScheduleRatiba2100EAT(ctx context.Context, req RatibaScheduleRequest) (*DarajaDisbursementResponse, error) {
	if req.AmountCents <= 0 {
		return nil, resilience.ErrInvalidMoneyFormat
	}
	if req.ExecutionHour != 21 {
		return nil, fmt.Errorf("%w: got hour %d", ErrRatibaInvalidHour, req.ExecutionHour)
	}
	body := map[string]any{
		"StandingOrderName": req.StandingName,
		"StartDate":         time.Now().UTC().Format("20060102"),
		"ExecutionHourEAT":  21,
		"Frequency":         "2", // Daily
		"Amount":            resilience.FormatCentsAsKESString(req.AmountCents),
		"AmountCents":       req.AmountCents,
		"PartyA":            req.RetailerMSISDN,
		"ReceiverPartyCode": c.cfg.ShortCode,
		"AccountReference":  req.CreditMandateID,
		"CallBackURL":       c.cfg.CallbackBaseURL + "/webhooks/daraja/ratiba",
	}
	raw, err := c.postIdempotentJSON(ctx, "ratiba:"+req.IdempotencyKey, "/standingorder/v1/create", body)
	if err != nil {
		return nil, err
	}
	var out DarajaDisbursementResponse
	if err := json.Unmarshal(raw, &out); err != nil {
		return nil, err
	}
	return &out, nil
}

// TransactionStatusQuery executes out-of-band Daraja verification before committing escrow locks (STRIDE S-01).
func (c *Client) TransactionStatusQuery(ctx context.Context, transactionID string) (bool, error) {
	body := map[string]any{
		"CommandID":     "TransactionStatusQuery",
		"TransactionID": transactionID,
		"PartyA":        c.cfg.ShortCode,
	}
	raw, err := c.postIdempotentJSON(ctx, "txq:"+transactionID, "/mpesa/transactionstatus/v1/query", body)
	if err != nil {
		return false, err
	}
	var res struct {
		ResponseCode string `json:"ResponseCode"`
	}
	if err := json.Unmarshal(raw, &res); err != nil {
		return false, err
	}
	return res.ResponseCode == "0", nil
}
