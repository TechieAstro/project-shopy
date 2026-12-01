package grpcserver

import (
	"context"
	"crypto/ed25519"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"strconv"
	"time"

	"github.com/project-shopy/gateway_integrations/internal/africastalking"
	"github.com/project-shopy/gateway_integrations/internal/daraja"
	"github.com/project-shopy/gateway_integrations/internal/resilience"
	"google.golang.org/grpc"
	"google.golang.org/grpc/codes"
	"google.golang.org/grpc/encoding"
	"google.golang.org/grpc/metadata"
	"google.golang.org/grpc/status"
)

const JSONCodecName = "shopy-json"

func init() {
	encoding.RegisterCodec(jsonCodec{})
}

type jsonCodec struct{}

func (jsonCodec) Marshal(v any) ([]byte, error)   { return json.Marshal(v) }
func (jsonCodec) Unmarshal(d []byte, v any) error { return json.Unmarshal(d, v) }
func (jsonCodec) Name() string                    { return JSONCodecName }

type GatewayService interface {
	InitiateSTKPush(ctx context.Context, req *daraja.STKPushRequest) (*daraja.STKPushResponse, error)
	ExecuteB2BSettlement(ctx context.Context, req *daraja.B2BSettlementRequest) (*daraja.DarajaDisbursementResponse, error)
	ScheduleRatibaSweep(ctx context.Context, req *daraja.RatibaScheduleRequest) (*daraja.DarajaDisbursementResponse, error)
	DispatchDeliveryOTP(ctx context.Context, req *OTPDispatchRequest) (*OTPDispatchResponse, error)
}

type OTPDispatchRequest struct {
	MSISDN   string `json:"msisdn"`
	OrderRef string `json:"order_ref"`
	OTP4     string `json:"otp4"`
}

type OTPDispatchResponse struct {
	Dispatched bool `json:"dispatched"`
}

type ServerImpl struct {
	darajaClient *daraja.Client
	smsClient    *africastalking.SMSClient
}

func NewServerImpl(dc *daraja.Client, sc *africastalking.SMSClient) *ServerImpl {
	return &ServerImpl{darajaClient: dc, smsClient: sc}
}

func (s *ServerImpl) InitiateSTKPush(ctx context.Context, req *daraja.STKPushRequest) (*daraja.STKPushResponse, error) {
	return s.darajaClient.InitiateSTKPush(ctx, *req)
}

func (s *ServerImpl) ExecuteB2BSettlement(ctx context.Context, req *daraja.B2BSettlementRequest) (*daraja.DarajaDisbursementResponse, error) {
	return s.darajaClient.ExecuteB2BProducerSettlement(ctx, *req)
}

func (s *ServerImpl) ScheduleRatibaSweep(ctx context.Context, req *daraja.RatibaScheduleRequest) (*daraja.DarajaDisbursementResponse, error) {
	return s.darajaClient.ScheduleRatiba2100EAT(ctx, *req)
}

func (s *ServerImpl) DispatchDeliveryOTP(ctx context.Context, req *OTPDispatchRequest) (*OTPDispatchResponse, error) {
	if err := s.smsClient.SendDeliveryOTP(ctx, req.MSISDN, req.OrderRef, req.OTP4); err != nil {
		return nil, err
	}
	return &OTPDispatchResponse{Dispatched: true}, nil
}

// Ed25519AuthUnaryInterceptor verifies short-lived Ed25519 service metadata on every gRPC call.
func Ed25519AuthUnaryInterceptor(trusted map[string]ed25519.PublicKey) grpc.UnaryServerInterceptor {
	return func(ctx context.Context, req any, info *grpc.UnaryServerInfo, handler grpc.UnaryHandler) (any, error) {
		if len(trusted) == 0 {
			return handler(ctx, req)
		}
		md, ok := metadata.FromIncomingContext(ctx)
		if !ok {
			return nil, status.Error(codes.Unauthenticated, "missing gRPC auth metadata")
		}
		svcVals := md.Get("x-shopy-service-id")
		tsVals := md.Get("x-shopy-timestamp")
		sigVals := md.Get("x-shopy-ed25519-sig")
		if len(svcVals) == 0 || len(tsVals) == 0 || len(sigVals) == 0 {
			return nil, status.Error(codes.Unauthenticated, "incomplete Ed25519 gRPC headers")
		}
		pub, exists := trusted[svcVals[0]]
		if !exists || len(pub) != ed25519.PublicKeySize {
			return nil, status.Error(codes.PermissionDenied, "unknown service identity")
		}
		ts, err := strconv.ParseInt(tsVals[0], 10, 64)
		if err != nil {
			return nil, status.Error(codes.Unauthenticated, "invalid timestamp")
		}
		diff := time.Now().UTC().Unix() - ts
		if diff < -60 || diff > 60 {
			return nil, status.Error(codes.Unauthenticated, "expired service token")
		}
		sig, err := hex.DecodeString(sigVals[0])
		if err != nil || len(sig) != ed25519.SignatureSize {
			return nil, status.Error(codes.Unauthenticated, "invalid signature encoding")
		}
		msg := []byte(fmt.Sprintf("%s|%s|%s", svcVals[0], tsVals[0], info.FullMethod))
		if !ed25519.Verify(pub, msg, sig) {
			return nil, status.Error(codes.Unauthenticated, "Ed25519 signature verification failed")
		}
		return handler(ctx, req)
	}
}

// AttachGRPCServiceAuth signs outgoing gRPC metadata with the caller's Ed25519 key.
func AttachGRPCServiceAuth(ctx context.Context, serviceID, fullMethod string, priv ed25519.PrivateKey) context.Context {
	tsStr := strconv.FormatInt(time.Now().UTC().Unix(), 10)
	msg := []byte(fmt.Sprintf("%s|%s|%s", serviceID, tsStr, fullMethod))
	sig := ed25519.Sign(priv, msg)
	return metadata.NewOutgoingContext(ctx, metadata.Pairs(
		"x-shopy-service-id", serviceID,
		"x-shopy-timestamp", tsStr,
		"x-shopy-ed25519-sig", hex.EncodeToString(sig),
	))
}

func RegisterGatewayService(s *grpc.Server, srv GatewayService) {
	s.RegisterService(&grpc.ServiceDesc{
		ServiceName: "shopy.gateway.v1.GatewayService",
		HandlerType: (*GatewayService)(nil),
		Methods: []grpc.MethodDesc{
			{
				MethodName: "InitiateSTKPush",
				Handler: func(srv any, ctx context.Context, dec func(any) error, interceptor grpc.UnaryServerInterceptor) (any, error) {
					in := new(daraja.STKPushRequest)
					if err := dec(in); err != nil {
						return nil, err
					}
					if interceptor == nil {
						return srv.(GatewayService).InitiateSTKPush(ctx, in)
					}
					info := &grpc.UnaryServerInfo{Server: srv, FullMethod: "/shopy.gateway.v1.GatewayService/InitiateSTKPush"}
					return interceptor(ctx, in, info, func(ctx context.Context, req any) (any, error) {
						return srv.(GatewayService).InitiateSTKPush(ctx, req.(*daraja.STKPushRequest))
					})
				},
			},
			{
				MethodName: "ExecuteB2BSettlement",
				Handler: func(srv any, ctx context.Context, dec func(any) error, interceptor grpc.UnaryServerInterceptor) (any, error) {
					in := new(daraja.B2BSettlementRequest)
					if err := dec(in); err != nil {
						return nil, err
					}
					if interceptor == nil {
						return srv.(GatewayService).ExecuteB2BSettlement(ctx, in)
					}
					info := &grpc.UnaryServerInfo{Server: srv, FullMethod: "/shopy.gateway.v1.GatewayService/ExecuteB2BSettlement"}
					return interceptor(ctx, in, info, func(ctx context.Context, req any) (any, error) {
						return srv.(GatewayService).ExecuteB2BSettlement(ctx, req.(*daraja.B2BSettlementRequest))
					})
				},
			},
			{
				MethodName: "ScheduleRatibaSweep",
				Handler: func(srv any, ctx context.Context, dec func(any) error, interceptor grpc.UnaryServerInterceptor) (any, error) {
					in := new(daraja.RatibaScheduleRequest)
					if err := dec(in); err != nil {
						return nil, err
					}
					if interceptor == nil {
						return srv.(GatewayService).ScheduleRatibaSweep(ctx, in)
					}
					info := &grpc.UnaryServerInfo{Server: srv, FullMethod: "/shopy.gateway.v1.GatewayService/ScheduleRatibaSweep"}
					return interceptor(ctx, in, info, func(ctx context.Context, req any) (any, error) {
						return srv.(GatewayService).ScheduleRatibaSweep(ctx, req.(*daraja.RatibaScheduleRequest))
					})
				},
			},
			{
				MethodName: "DispatchDeliveryOTP",
				Handler: func(srv any, ctx context.Context, dec func(any) error, interceptor grpc.UnaryServerInterceptor) (any, error) {
					in := new(OTPDispatchRequest)
					if err := dec(in); err != nil {
						return nil, err
					}
					if interceptor == nil {
						return srv.(GatewayService).DispatchDeliveryOTP(ctx, in)
					}
					info := &grpc.UnaryServerInfo{Server: srv, FullMethod: "/shopy.gateway.v1.GatewayService/DispatchDeliveryOTP"}
					return interceptor(ctx, in, info, func(ctx context.Context, req any) (any, error) {
						return srv.(GatewayService).DispatchDeliveryOTP(ctx, req.(*OTPDispatchRequest))
					})
				},
			},
		},
	}, srv)
}

// Keep resilience imported for shared types when used by main.
var _ = resilience.ErrUnauthorizedService
