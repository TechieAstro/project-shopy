package etims

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"time"

	"github.com/project-shopy/gateway_integrations/internal/kafka"
	"github.com/project-shopy/gateway_integrations/internal/resilience"
)

const KraTotRateBps int64 = 150 // 1.50% KRA Turnover Tax

type LineItem struct {
	SKUCode        string              `json:"itemCd"`
	ItemName       string              `json:"itemNm"`
	QtyUnits       int64               `json:"qty"`
	UnitPriceCents resilience.KesCents `json:"prcCents"`
	TotalCents     resilience.KesCents `json:"totAmtCents"`
	TaxableCents   resilience.KesCents `json:"taxblAmtCents"`
	VatCents       resilience.KesCents `json:"taxAmtCents"`
}

type InvoicePayload struct {
	MerchantKRAPIN  string              `json:"tin"`
	DeviceSCUID     string              `json:"bhfId"`
	InvoiceNumber   string              `json:"invcNo"`
	ReceiptTypeCode string              `json:"rcptTyCd"`
	TotalCents      resilience.KesCents `json:"totAmtCents"`
	TotProvision150 resilience.KesCents `json:"totProvision150Cents"`
	Items           []LineItem          `json:"itemList"`
	PayloadSHA256   string              `json:"payloadSha256"`
	Ed25519SigHex   string              `json:"ed25519SigHex"`
}

type MonthlyTOTSummary struct {
	RetailerID       string              `json:"retailer_id"`
	MerchantKRAPIN   string              `json:"kra_pin"`
	PeriodYYYYMM     string              `json:"period_yyyymm"`
	GrossSalesCents  resilience.KesCents `json:"gross_sales_cents"`
	TotLiability150  resilience.KesCents `json:"tot_liability_cents"`
	InvoiceCount     int64               `json:"invoice_count"`
}

type Adapter struct {
	baseURL    string
	httpClient *http.Client
	cb         *resilience.CircuitBreaker
	tb         *resilience.TokenBucket
	producer   kafka.EventProducer
	signerKey  ed25519.PrivateKey
}

func NewAdapter(baseURL string, signerKey ed25519.PrivateKey, producer kafka.EventProducer, hc *http.Client) *Adapter {
	if hc == nil {
		hc = &http.Client{Timeout: 8 * time.Second}
	}
	return &Adapter{
		baseURL:    baseURL,
		httpClient: hc,
		cb:         resilience.NewCircuitBreaker(3, 50*time.Millisecond, 2*time.Second),
		tb:         resilience.NewTokenBucket(40, 20.0),
		producer:   producer,
		signerKey:  signerKey,
	}
}

// FormatAndSignInvoice builds an exact integer-cent KRA eTIMS invoice with 1.5% TOT provisioning.
func (a *Adapter) FormatAndSignInvoice(
	kraPIN, scuID, invoiceNo string,
	items []LineItem,
) (*InvoicePayload, error) {
	if kraPIN == "" || scuID == "" || invoiceNo == "" || len(items) == 0 {
		return nil, errors.New("missing required eTIMS invoice fields")
	}

	var totalCents resilience.KesCents
	for i := range items {
		if items[i].QtyUnits <= 0 || items[i].UnitPriceCents <= 0 {
			return nil, resilience.ErrInvalidMoneyFormat
		}
		lineTotal := items[i].QtyUnits * items[i].UnitPriceCents
		items[i].TotalCents = lineTotal
		if items[i].TaxableCents == 0 {
			items[i].TaxableCents = lineTotal
		}
		totalCents += lineTotal
	}

	totProvision, err := resilience.ComputeBpsFloor(totalCents, KraTotRateBps)
	if err != nil {
		return nil, err
	}

	inv := &InvoicePayload{
		MerchantKRAPIN:  kraPIN,
		DeviceSCUID:     scuID,
		InvoiceNumber:   invoiceNo,
		ReceiptTypeCode: "S",
		TotalCents:      totalCents,
		TotProvision150: totProvision,
		Items:           items,
	}

	canonical, err := json.Marshal(inv)
	if err != nil {
		return nil, err
	}
	digest := sha256.Sum256(canonical)
	inv.PayloadSHA256 = hex.EncodeToString(digest[:])
	if len(a.signerKey) == ed25519.PrivateKeySize {
		sig := ed25519.Sign(a.signerKey, digest[:])
		inv.Ed25519SigHex = hex.EncodeToString(sig)
	}
	return inv, nil
}

// SubmitAsync submits an invoice with circuit-breaker retries, routing exhausted failures to Kafka DLQ.
func (a *Adapter) SubmitAsync(ctx context.Context, inv *InvoicePayload) error {
	raw, err := json.Marshal(inv)
	if err != nil {
		return err
	}
	msg := kafka.EventMessage{
		Topic:          kafka.TopicETIMSInvoices,
		Key:            inv.MerchantKRAPIN + ":" + inv.InvoiceNumber,
		IdempotencyKey: "etims:" + inv.InvoiceNumber,
		Payload:        raw,
	}

	return kafka.ProcessWithDLQ(ctx, a.producer, msg, 3, 20*time.Millisecond, func(callCtx context.Context, m kafka.EventMessage) error {
		return resilience.ExecuteWithBackoff(callCtx, a.cb, a.tb, 1, 0, func(httpCtx context.Context) error {
			req, rErr := http.NewRequestWithContext(httpCtx, http.MethodPost, a.baseURL+"/etims/trnsSales/saveSales", bytes.NewReader(m.Payload))
			if rErr != nil {
				return rErr
			}
			req.Header.Set("Content-Type", "application/json")
			resp, dErr := a.httpClient.Do(req)
			if dErr != nil {
				return dErr
			}
			defer resp.Body.Close()
			if resp.StatusCode < 200 || resp.StatusCode >= 300 {
				return fmt.Errorf("eTIMS HTTP %d", resp.StatusCode)
			}
			return nil
		})
	})
}

// BuildMonthlyTOTSummary computes the 1.5% KRA Turnover Tax ledger summary strictly in integer cents.
func BuildMonthlyTOTSummary(
	retailerID, kraPIN, periodYYYYMM string,
	grossSalesCents resilience.KesCents,
	invoiceCount int64,
) (*MonthlyTOTSummary, error) {
	tot, err := resilience.ComputeBpsFloor(grossSalesCents, KraTotRateBps)
	if err != nil {
		return nil, err
	}
	return &MonthlyTOTSummary{
		RetailerID:      retailerID,
		MerchantKRAPIN:  kraPIN,
		PeriodYYYYMM:    periodYYYYMM,
		GrossSalesCents: grossSalesCents,
		TotLiability150: tot,
		InvoiceCount:    invoiceCount,
	}, nil
}
