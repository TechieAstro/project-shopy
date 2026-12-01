package africastalking

import (
	"context"
	"fmt"
	"net/http"
	"net/url"
	"strings"
	"time"

	"github.com/project-shopy/gateway_integrations/internal/resilience"
)

type SMSClient struct {
	baseURL    string
	username   string
	apiKey     string
	httpClient *http.Client
	cb         *resilience.CircuitBreaker
	tb         *resilience.TokenBucket
}

func NewSMSClient(baseURL, username, apiKey string, hc *http.Client) *SMSClient {
	if hc == nil {
		hc = &http.Client{Timeout: 5 * time.Second}
	}
	return &SMSClient{
		baseURL:    baseURL,
		username:   username,
		apiKey:     apiKey,
		httpClient: hc,
		cb:         resilience.NewCircuitBreaker(3, 50*time.Millisecond, 1*time.Second),
		tb:         resilience.NewTokenBucket(30, 15.0),
	}
}

func (s *SMSClient) sendSMS(ctx context.Context, toMSISDN, message string) error {
	form := url.Values{}
	form.Set("username", s.username)
	form.Set("to", toMSISDN)
	form.Set("message", message)

	return resilience.ExecuteWithBackoff(ctx, s.cb, s.tb, 3, 20*time.Millisecond, func(callCtx context.Context) error {
		req, err := http.NewRequestWithContext(
			callCtx, http.MethodPost, s.baseURL+"/version1/messaging", strings.NewReader(form.Encode()),
		)
		if err != nil {
			return err
		}
		req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
		req.Header.Set("apiKey", s.apiKey)
		resp, err := s.httpClient.Do(req)
		if err != nil {
			return err
		}
		defer resp.Body.Close()
		if resp.StatusCode < 200 || resp.StatusCode >= 300 {
			return fmt.Errorf("africastalking SMS status %d", resp.StatusCode)
		}
		return nil
	})
}

func (s *SMSClient) SendDeniReminder(ctx context.Context, toMSISDN, dukaName string, balanceCents resilience.KesCents, kiswahili bool) error {
	amt := resilience.FormatCentsAsKESString(balanceCents)
	var msg string
	if kiswahili {
		msg = fmt.Sprintf("SHOPY Deni: Salio lako katika %s ni KES %s. Tafadhali lipa kupitia M-PESA Till.", dukaName, amt)
	} else {
		msg = fmt.Sprintf("SHOPY Deni Reminder: Your tab balance at %s is KES %s. Pay via M-PESA Till.", dukaName, amt)
	}
	return s.sendSMS(ctx, toMSISDN, msg)
}

func (s *SMSClient) SendDeliveryOTP(ctx context.Context, toMSISDN, orderRef, otp4 string) error {
	msg := fmt.Sprintf("SHOPY Delivery OTP for %s: %s. Share with rider ONLY after inspecting goods.", orderRef, otp4)
	return s.sendSMS(ctx, toMSISDN, msg)
}
