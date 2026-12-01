package africastalking

import (
	"encoding/json"
	"fmt"
	"net/http"
	"strings"
	"sync"

	"github.com/project-shopy/gateway_integrations/internal/kafka"
	"github.com/project-shopy/gateway_integrations/internal/resilience"
)

type ConsumerProfile struct {
	MSISDN            string
	SavedPlusCode     string
	DeniBalanceCents  resilience.KesCents
	ActiveOrderCode   string
	ActiveDeliveryOTP string
	QuickItems        []QuickReorderItem
}

type QuickReorderItem struct {
	SKUCode    string
	Label      string
	PriceCents resilience.KesCents
}

type USSDOrderEvent struct {
	SessionID   string              `json:"session_id"`
	MSISDN      string              `json:"msisdn"`
	PlusCode    string              `json:"plus_code"`
	SKUCode     string              `json:"sku_code"`
	AmountCents resilience.KesCents `json:"amount_cents"`
	IsMtaaWave  bool                `json:"is_mtaa_wave"`
}

type ProfileLookup interface {
	LookupByMSISDN(msisdn string) (*ConsumerProfile, bool)
}

type MemoryProfileStore struct {
	mu       sync.RWMutex
	profiles map[string]*ConsumerProfile
}

func NewMemoryProfileStore() *MemoryProfileStore {
	return &MemoryProfileStore{profiles: make(map[string]*ConsumerProfile)}
}

func (m *MemoryProfileStore) Put(p *ConsumerProfile) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.profiles[p.MSISDN] = p
}

func (m *MemoryProfileStore) LookupByMSISDN(msisdn string) (*ConsumerProfile, bool) {
	m.mu.RLock()
	defer m.mu.RUnlock()
	p, ok := m.profiles[msisdn]
	return p, ok
}

type USSDHandler struct {
	profiles ProfileLookup
	producer kafka.EventProducer
	mu       sync.Mutex
	langPref map[string]string // sessionID -> "en" | "sw"
}

func NewUSSDHandler(profiles ProfileLookup, producer kafka.EventProducer) *USSDHandler {
	return &USSDHandler{
		profiles: profiles,
		producer: producer,
		langPref: make(map[string]string),
	}
}

// ServeHTTP handles Africa's Talking USSD webhook POST form submissions.
func (h *USSDHandler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if err := r.ParseForm(); err != nil {
		http.Error(w, "bad form", http.StatusBadRequest)
		return
	}

	sessionID := r.FormValue("sessionId")
	phone := r.FormValue("phoneNumber")
	text := strings.TrimSpace(r.FormValue("text"))
	if sessionID == "" || phone == "" {
		http.Error(w, "missing sessionId or phoneNumber", http.StatusBadRequest)
		return
	}

	prof, ok := h.profiles.LookupByMSISDN(phone)
	if !ok {
		w.Header().Set("Content-Type", "text/plain")
		_, _ = w.Write([]byte("END Karibu SHOPY. Register at your nearest Zimmerman duka to activate USSD."))
		return
	}

	reply := h.EvaluateSession(r, sessionID, prof, text)
	w.Header().Set("Content-Type", "text/plain")
	_, _ = w.Write([]byte(reply))
}

func (h *USSDHandler) EvaluateSession(r *http.Request, sessionID string, prof *ConsumerProfile, text string) string {
	h.mu.Lock()
	lang := h.langPref[sessionID]
	if lang == "" {
		lang = "en"
	}
	h.mu.Unlock()

	if text == "" {
		return h.mainMenu(lang)
	}

	parts := strings.Split(text, "*")
	switch parts[0] {
	case "1":
		if len(parts) == 1 {
			if len(prof.QuickItems) == 0 {
				return "END No saved quick-reorder items found."
			}
			var sb strings.Builder
			if lang == "sw" {
				sb.WriteString(fmt.Sprintf("CON Agiza kwa Plus Code %s:\n", prof.SavedPlusCode))
			} else {
				sb.WriteString(fmt.Sprintf("CON Quick Reorder to %s:\n", prof.SavedPlusCode))
			}
			for idx, item := range prof.QuickItems {
				waveTag := ""
				if item.PriceCents < 25000 {
					waveTag = " [Mtaa Wave]"
				}
				sb.WriteString(fmt.Sprintf("%d. %s - KES %s%s\n",
					idx+1, item.Label, resilience.FormatCentsAsKESString(item.PriceCents), waveTag))
			}
			return strings.TrimRight(sb.String(), "\n")
		}
		if len(parts) == 2 {
			choice := 0
			for _, ch := range parts[1] {
				if ch < '0' || ch > '9' {
					return "END Invalid selection."
				}
				choice = choice*10 + int(ch-'0')
			}
			if choice < 1 || choice > len(prof.QuickItems) {
				return "END Invalid item selection."
			}
			item := prof.QuickItems[choice-1]
			isWave := item.PriceCents < 25000
			evBytes, _ := json.Marshal(USSDOrderEvent{
				SessionID:   sessionID,
				MSISDN:      prof.MSISDN,
				PlusCode:    prof.SavedPlusCode,
				SKUCode:     item.SKUCode,
				AmountCents: item.PriceCents,
				IsMtaaWave:  isWave,
			})
			_ = h.producer.Publish(r.Context(), kafka.EventMessage{
				Topic:          kafka.TopicUSSDSales,
				Key:            prof.MSISDN,
				IdempotencyKey: "ussd:" + sessionID + ":" + item.SKUCode,
				Payload:        evBytes,
			})
			if isWave {
				return fmt.Sprintf(
					"END M-PESA STK sent for %s (KES %s). Queued into 30-min Mtaa Wave loop to %s.",
					item.Label, resilience.FormatCentsAsKESString(item.PriceCents), prof.SavedPlusCode,
				)
			}
			return fmt.Sprintf(
				"END M-PESA STK sent for %s (KES %s) to %s.",
				item.Label, resilience.FormatCentsAsKESString(item.PriceCents), prof.SavedPlusCode,
			)
		}
		return "END Invalid menu path."

	case "2":
		if lang == "sw" {
			return fmt.Sprintf("END Deni la Wateja: KES %s. Lipa kwa M-PESA Till ya duka.",
				resilience.FormatCentsAsKESString(prof.DeniBalanceCents))
		}
		return fmt.Sprintf("END Your Digital Deni Balance: KES %s.",
			resilience.FormatCentsAsKESString(prof.DeniBalanceCents))

	case "3":
		if prof.ActiveOrderCode == "" {
			return "END No active deliveries in transit."
		}
		return fmt.Sprintf("END Order %s in transit. Share Doorstep OTP: %s only upon inspection.",
			prof.ActiveOrderCode, prof.ActiveDeliveryOTP)

	case "4":
		h.mu.Lock()
		if lang == "en" {
			lang = "sw"
		} else {
			lang = "en"
		}
		h.langPref[sessionID] = lang
		h.mu.Unlock()
		return h.mainMenu(lang)

	default:
		return "END Invalid option."
	}
}

func (h *USSDHandler) mainMenu(lang string) string {
	if lang == "sw" {
		return "CON SHOPY Mtaa:\n1. Agiza Haraka (Plus Code)\n2. Angalia Deni\n3. Fuatilia Oda na OTP\n4. English"
	}
	return "CON SHOPY Kenya:\n1. Quick Reorder (Plus Code)\n2. Check Deni Balance\n3. Track Order & OTP\n4. Kiswahili"
}
