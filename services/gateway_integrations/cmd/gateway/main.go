package main

import (
	"context"
	"crypto/ed25519"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"strings"
	"syscall"
	"time"

	"github.com/project-shopy/gateway_integrations/internal/africastalking"
	"github.com/project-shopy/gateway_integrations/internal/daraja"
	"github.com/project-shopy/gateway_integrations/internal/grpcserver"
	"github.com/project-shopy/gateway_integrations/internal/kafka"
	"github.com/project-shopy/gateway_integrations/internal/resilience"
	"github.com/project-shopy/gateway_integrations/internal/whatsapp"
	"google.golang.org/grpc"
)

func main() {
	httpAddr := envOrDefault("SHOPY_HTTP_ADDR", ":8080")
	grpcAddr := envOrDefault("SHOPY_GRPC_ADDR", ":9090")
	brokersCSV := os.Getenv("SHOPY_KAFKA_BROKERS")

	var producer kafka.EventProducer
	if brokersCSV != "" {
		producer = kafka.NewKafkaGoProducer(strings.Split(brokersCSV, ","))
	} else {
		producer = kafka.NewMemoryBroker()
	}
	defer producer.Close()

	idem := resilience.NewMemoryIdempotencyStore()
	darajaCfg := daraja.Config{
		BaseURL:         envOrDefault("SHOPY_DARAJA_BASE_URL", "https://sandbox.safaricom.co.ke"),
		ConsumerKey:     os.Getenv("SHOPY_DARAJA_KEY"),
		ConsumerSecret:  os.Getenv("SHOPY_DARAJA_SECRET"),
		ShortCode:       envOrDefault("SHOPY_DARAJA_SHORTCODE", "174379"),
		PassKey:         os.Getenv("SHOPY_DARAJA_PASSKEY"),
		CallbackBaseURL: envOrDefault("SHOPY_CALLBACK_BASE_URL", "https://api.shopy.co.ke"),
		WebhookSecret:   []byte(os.Getenv("SHOPY_DARAJA_WEBHOOK_SECRET")),
	}
	darajaClient := daraja.NewClient(darajaCfg, idem)
	darajaWebhook, err := daraja.NewWebhookHandler(darajaCfg.WebhookSecret, nil, idem, producer)
	if err != nil {
		log.Fatalf("init daraja webhook: %v", err)
	}

	profiles := africastalking.NewMemoryProfileStore()
	ussdHandler := africastalking.NewUSSDHandler(profiles, producer)
	smsClient := africastalking.NewSMSClient(
		envOrDefault("SHOPY_AT_BASE_URL", "https://api.africastalking.com"),
		envOrDefault("SHOPY_AT_USERNAME", "shopy"),
		os.Getenv("SHOPY_AT_API_KEY"),
		nil,
	)

	waHandler := whatsapp.NewWebhookHandler(
		os.Getenv("SHOPY_WA_VERIFY_TOKEN"),
		[]byte(os.Getenv("SHOPY_WA_APP_SECRET")),
		nil,
		idem,
		producer,
	)

	mux := http.NewServeMux()
	mux.HandleFunc("/healthz", func(w http.ResponseWriter, _ *http.Request) {
		w.WriteHeader(http.StatusOK)
		_, _ = w.Write([]byte(`{"status":"ok"}`))
	})
	mux.HandleFunc("/webhooks/daraja/stk", darajaWebhook.HandleSTKCallback)
	mux.HandleFunc("/webhooks/daraja/buygoods", darajaWebhook.HandleBuyGoodsConfirmation)
	mux.Handle("/webhooks/ussd", ussdHandler)
	mux.Handle("/webhooks/whatsapp", waHandler)

	httpSrv := &http.Server{
		Addr:              httpAddr,
		Handler:           mux,
		ReadHeaderTimeout: 5 * time.Second,
	}

	grpcLis, err := net.Listen("tcp", grpcAddr)
	if err != nil {
		log.Fatalf("listen grpc: %v", err)
	}
	grpcSrv := grpc.NewServer(
		grpc.UnaryInterceptor(grpcserver.Ed25519AuthUnaryInterceptor(map[string]ed25519.PublicKey{})),
	)
	grpcserver.RegisterGatewayService(grpcSrv, grpcserver.NewServerImpl(darajaClient, smsClient))

	go func() {
		log.Printf("gateway REST listening on %s", httpAddr)
		if err := httpSrv.ListenAndServe(); err != nil && err != http.ErrServerClosed {
			log.Fatalf("http server: %v", err)
		}
	}()
	go func() {
		log.Printf("gateway gRPC listening on %s", grpcAddr)
		if err := grpcSrv.Serve(grpcLis); err != nil {
			log.Fatalf("grpc server: %v", err)
		}
	}()

	sigCh := make(chan os.Signal, 1)
	signal.Notify(sigCh, syscall.SIGINT, syscall.SIGTERM)
	<-sigCh

	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_ = httpSrv.Shutdown(ctx)
	grpcSrv.GracefulStop()
}

func envOrDefault(k, def string) string {
	if v := os.Getenv(k); v != "" {
		return v
	}
	return def
}
