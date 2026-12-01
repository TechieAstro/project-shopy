package whatsapp

import (
	"crypto/subtle"
	"encoding/json"
	"io"
	"net/http"
	"strings"

	"github.com/project-shopy/gateway_integrations/internal/kafka"
	"github.com/project-shopy/gateway_integrations/internal/resilience"
)

type CatalogEntry struct {
	SKUCode             string              `json:"sku_code"`
	Title               string              `json:"title"`
	DukaPriceCents      resilience.KesCents `json:"duka_price_cents"`
	NonBindingRRPCents  resilience.KesCents `json:"non_binding_rrp_cents"`
}

type WhatsAppOrderEvent struct {
	MessageID   string              `json:"message_id"`
	FromMSISDN  string              `json:"from_msisdn"`
	SKUCode     string              `json:"sku_code"`
	AmountCents resilience.KesCents `json:"amount_cents"`
	MtaaWave    bool                `json:"mtaa_wave"`
}

type WhatsAppDisputeEvent struct {
	MessageID  string `json:"message_id"`
	FromMSISDN string `json:"from_msisdn"`
	MediaID    string `json:"media_id"`
	MediaSHA   string `json:"media_sha256"`
	Caption    string `json:"caption"`
}

type WebhookPayload struct {
	Entry []struct {
		Changes []struct {
			Value struct {
				Messages []struct {
					ID   string `json:"id"`
					From string `json:"from"`
					Type string `json:"type"`
					Text *struct {
						Body string `json:"body"`
					} `json:"text,omitempty"`
					Interactive *struct {
						Type      string `json:"type"`
						ListReply *struct {
							ID    string `json:"id"`
							Title string `json:"title"`
						} `json:"list_reply,omitempty"`
					} `json:"interactive,omitempty"`
					Image *struct {
						ID      string `json:"id"`
						SHA256  string `json:"sha256"`
						Caption string `json:"caption"`
					} `json:"image,omitempty"`
				} `json:"messages"`
			} `json:"value"`
		} `json:"changes"`
	} `json:"entry"`
}

type WebhookHandler struct {
	verifyToken string
	appSecret   []byte
	catalog     map[string]CatalogEntry
	idem        resilience.IdempotencyStore
	producer    kafka.EventProducer
}

func NewWebhookHandler(
	verifyToken string,
	appSecret []byte,
	catalog []CatalogEntry,
	idem resilience.IdempotencyStore,
	producer kafka.EventProducer,
) *WebhookHandler {
	catMap := make(map[string]CatalogEntry, len(catalog))
	for _, c := range catalog {
		catMap[c.SKUCode] = c
	}
	return &WebhookHandler{
		verifyToken: verifyToken,
		appSecret:   appSecret,
		catalog:     catMap,
		idem:        idem,
		producer:    producer,
	}
}

func (h *WebhookHandler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if r.Method == http.MethodGet {
		mode := r.URL.Query().Get("hub.mode")
		token := r.URL.Query().Get("hub.verify_token")
		challenge := r.URL.Query().Get("hub.challenge")
		if mode == "subscribe" && subtle.ConstantTimeCompare([]byte(token), []byte(h.verifyToken)) == 1 {
			w.WriteHeader(http.StatusOK)
			_, _ = w.Write([]byte(challenge))
			return
		}
		http.Error(w, "forbidden", http.StatusForbidden)
		return
	}
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}

	body, err := io.ReadAll(io.LimitReader(r.Body, 1<<20))
	if err != nil {
		http.Error(w, "bad body", http.StatusBadRequest)
		return
	}
	if len(h.appSecret) > 0 {
		sig := r.Header.Get("X-Hub-Signature-256")
		if err := resilience.VerifyHMACSHA256Hex(h.appSecret, body, sig); err != nil {
			http.Error(w, "invalid signature", http.StatusUnauthorized)
			return
		}
	}

	var payload WebhookPayload
	if err := json.Unmarshal(body, &payload); err != nil {
		http.Error(w, "invalid JSON", http.StatusBadRequest)
		return
	}

	respActions := make([]string, 0)
	for _, entry := range payload.Entry {
		for _, ch := range entry.Changes {
			for _, msg := range ch.Value.Messages {
				if msg.ID == "" {
					continue
				}
				idemKey := "wa:" + msg.ID
				if rec, exists, err := h.idem.CheckOrReserve(r.Context(), idemKey, body); err != nil {
					http.Error(w, err.Error(), http.StatusConflict)
					return
				} else if exists {
					w.Header().Set("Content-Type", "application/json")
					w.WriteHeader(rec.StatusCode)
					_, _ = w.Write(rec.ResponseBody)
					return
				}

				switch msg.Type {
				case "text":
					if msg.Text != nil && strings.Contains(strings.ToLower(msg.Text.Body), "catalog") {
						respActions = append(respActions, "CATALOG_SENT")
					}
				case "interactive":
					if msg.Interactive != nil && msg.Interactive.ListReply != nil {
						sku := msg.Interactive.ListReply.ID
						if item, ok := h.catalog[sku]; ok {
							evBytes, _ := json.Marshal(WhatsAppOrderEvent{
								MessageID:   msg.ID,
								FromMSISDN:  msg.From,
								SKUCode:     sku,
								AmountCents: item.DukaPriceCents,
								MtaaWave:    item.DukaPriceCents < 25000,
							})
							_ = h.producer.Publish(r.Context(), kafka.EventMessage{
								Topic:          kafka.TopicWhatsAppOrders,
								Key:            msg.From,
								IdempotencyKey: idemKey,
								Payload:        evBytes,
							})
							if item.DukaPriceCents < 25000 {
								respActions = append(respActions, "ORDER_MTAA_WAVE_QUEUED")
							} else {
								respActions = append(respActions, "ORDER_EXPRESS_CREATED")
							}
						}
					}
				case "image":
					if msg.Image != nil && msg.Image.ID != "" {
						evBytes, _ := json.Marshal(WhatsAppDisputeEvent{
							MessageID:  msg.ID,
							FromMSISDN: msg.From,
							MediaID:    msg.Image.ID,
							MediaSHA:   msg.Image.SHA256,
							Caption:    msg.Image.Caption,
						})
						_ = h.producer.Publish(r.Context(), kafka.EventMessage{
							Topic:          kafka.TopicDisputesIntake,
							Key:            msg.From,
							IdempotencyKey: idemKey,
							Payload:        evBytes,
						})
						respActions = append(respActions, "DISPUTE_PHOTO_INTAKE")
					}
				}

				outBytes, _ := json.Marshal(map[string]any{"actions": respActions})
				_ = h.idem.Commit(r.Context(), idemKey, body, http.StatusOK, outBytes)
			}
		}
	}

	w.Header().Set("Content-Type", "application/json")
	_ = json.NewEncoder(w).Encode(map[string]any{"actions": respActions})
}
