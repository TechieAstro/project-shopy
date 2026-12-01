package kafka

import (
	"context"
	"errors"
	"fmt"
	"sync"
	"time"

	kafkago "github.com/segmentio/kafka-go"
)

const (
	TopicDarajaB2CLocked     = "shopy.daraja.b2c.locked"
	TopicDarajaB2BSettled    = "shopy.daraja.b2b.settled"
	TopicDarajaB2CPayout     = "shopy.daraja.b2c.payout"
	TopicETIMSInvoices       = "shopy.etims.invoices"
	TopicUSSDSales           = "shopy.ussd.orders"
	TopicWhatsAppOrders      = "shopy.whatsapp.orders"
	TopicDisputesIntake      = "shopy.disputes.intake"
	TopicDeniReminders       = "shopy.deni.reminders"
)

type EventMessage struct {
	Topic          string
	Key            string
	IdempotencyKey string
	Payload        []byte
	Headers        map[string]string
	Timestamp      time.Time
}

type EventProducer interface {
	Publish(ctx context.Context, msg EventMessage) error
	Close() error
}

// KafkaGoProducer wraps segmentio/kafka-go for Redpanda / Apache Kafka clusters.
type KafkaGoProducer struct {
	writer *kafkago.Writer
}

func NewKafkaGoProducer(brokers []string) *KafkaGoProducer {
	return &KafkaGoProducer{
		writer: &kafkago.Writer{
			Addr:         kafkago.TCP(brokers...),
			Balancer:     &kafkago.Hash{},
			RequiredAcks: kafkago.RequireAll,
			Async:        false,
		},
	}
}

func (p *KafkaGoProducer) Publish(ctx context.Context, msg EventMessage) error {
	hdrs := make([]kafkago.Header, 0, len(msg.Headers)+1)
	if msg.IdempotencyKey != "" {
		hdrs = append(hdrs, kafkago.Header{Key: "idempotency-key", Value: []byte(msg.IdempotencyKey)})
	}
	for k, v := range msg.Headers {
		hdrs = append(hdrs, kafkago.Header{Key: k, Value: []byte(v)})
	}
	ts := msg.Timestamp
	if ts.IsZero() {
		ts = time.Now().UTC()
	}
	return p.writer.WriteMessages(ctx, kafkago.Message{
		Topic:   msg.Topic,
		Key:     []byte(msg.Key),
		Value:   msg.Payload,
		Headers: hdrs,
		Time:    ts,
	})
}

func (p *KafkaGoProducer) Close() error {
	return p.writer.Close()
}

// MemoryBroker provides a deterministic, thread-safe in-memory Kafka/Redpanda broker for tests.
type MemoryBroker struct {
	mu     sync.RWMutex
	topics map[string][]EventMessage
}

func NewMemoryBroker() *MemoryBroker {
	return &MemoryBroker{
		topics: make(map[string][]EventMessage),
	}
}

func (m *MemoryBroker) Publish(_ context.Context, msg EventMessage) error {
	if msg.Topic == "" {
		return errors.New("kafka topic cannot be empty")
	}
	cp := msg
	cp.Payload = append([]byte(nil), msg.Payload...)
	if msg.Headers != nil {
		cp.Headers = make(map[string]string, len(msg.Headers))
		for k, v := range msg.Headers {
			cp.Headers[k] = v
		}
	}
	if cp.Timestamp.IsZero() {
		cp.Timestamp = time.Now().UTC()
	}

	m.mu.Lock()
	defer m.mu.Unlock()
	m.topics[msg.Topic] = append(m.topics[msg.Topic], cp)
	return nil
}

func (m *MemoryBroker) Close() error { return nil }

func (m *MemoryBroker) Messages(topic string) []EventMessage {
	m.mu.RLock()
	defer m.mu.RUnlock()
	src := m.topics[topic]
	out := make([]EventMessage, len(src))
	for i, msg := range src {
		out[i] = msg
		out[i].Payload = append([]byte(nil), msg.Payload...)
	}
	return out
}

// ProcessWithDLQ executes handler with up to maxRetries; if all retries fail, publishes to `<topic>.dlq`.
func ProcessWithDLQ(
	ctx context.Context,
	dlqProducer EventProducer,
	msg EventMessage,
	maxRetries int,
	retryDelay time.Duration,
	handler func(context.Context, EventMessage) error,
) error {
	if maxRetries < 1 {
		maxRetries = 1
	}
	var lastErr error
	delay := retryDelay
	for attempt := 1; attempt <= maxRetries; attempt++ {
		if ctx.Err() != nil {
			lastErr = ctx.Err()
			break
		}
		if err := handler(ctx, msg); err == nil {
			return nil
		} else {
			lastErr = err
		}
		if attempt < maxRetries && delay > 0 {
			t := time.NewTimer(delay)
			select {
			case <-ctx.Done():
				t.Stop()
				lastErr = ctx.Err()
				break
			case <-t.C:
			}
			delay *= 2
		}
	}

	headers := make(map[string]string, len(msg.Headers)+3)
	for k, v := range msg.Headers {
		headers[k] = v
	}
	headers["X-DLQ-Origin-Topic"] = msg.Topic
	headers["X-DLQ-Attempts"] = fmt.Sprintf("%d", maxRetries)
	if lastErr != nil {
		headers["X-DLQ-Reason"] = lastErr.Error()
	}

	dlqMsg := EventMessage{
		Topic:          msg.Topic + ".dlq",
		Key:            msg.Key,
		IdempotencyKey: msg.IdempotencyKey,
		Payload:        msg.Payload,
		Headers:        headers,
		Timestamp:      time.Now().UTC(),
	}
	if err := dlqProducer.Publish(ctx, dlqMsg); err != nil {
		return fmt.Errorf("handler failed (%v) and DLQ publish failed (%w)", lastErr, err)
	}
	return lastErr
}
