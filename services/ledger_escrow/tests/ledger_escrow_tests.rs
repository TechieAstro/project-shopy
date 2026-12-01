use chrono::{Duration, TimeZone, Utc};
use proptest::prelude::*;
use serde_json::json;
use shopy_ledger_escrow::credit::{CreditFacility, HitlReviewStatus};
use shopy_ledger_escrow::error::LedgerError;
use shopy_ledger_escrow::escrow::{
    B2bEscrowState, B2bOrder, B2cEscrowState, B2cOrder, DispatchBatchRef, LedgerChartAccounts,
};
use shopy_ledger_escrow::ffi_crypto::{sha256, Ed25519Keypair, MerkleAuditTree, ShopyManifestDomain};
use shopy_ledger_escrow::ledger::{AccountType, JournalRequest, LedgerEngine, Posting};
use shopy_ledger_escrow::money::{allocate_bps_splits, BpsSplitSpec, KesCents, BPS_DENOMINATOR};
use shopy_ledger_escrow::pg_repo::PgLedgerRepository;
use uuid::Uuid;

fn setup_ledger_and_chart() -> (LedgerEngine, LedgerChartAccounts, Uuid, Uuid, Uuid) {
    let seed = [0x42u8; 32];
    let kp = Ed25519Keypair::from_seed(&seed).expect("valid seed");
    let mut ledger = LedgerEngine::new(kp).expect("init ledger");

    let chart = LedgerChartAccounts {
        cash_mpesa_buy_goods: Uuid::new_v4(),
        escrow_b2c_liability: Uuid::new_v4(),
        escrow_b2b_liability: Uuid::new_v4(),
        credit_facility_receivable: Uuid::new_v4(),
        credit_repayment_clearing: Uuid::new_v4(),
        kra_tot_provision_liability: Uuid::new_v4(),
        platform_fee_revenue: Uuid::new_v4(),
        mpesa_refund_payable: Uuid::new_v4(),
        producer_recall_liability: Uuid::new_v4(),
    };

    ledger.create_account(
        chart.cash_mpesa_buy_goods,
        "CASH_MPESA_BUY_GOODS",
        AccountType::Asset,
        None,
        false,
    );
    ledger.create_account(
        chart.escrow_b2c_liability,
        "ESCROW_B2C_LIABILITY",
        AccountType::Liability,
        None,
        false,
    );
    ledger.create_account(
        chart.escrow_b2b_liability,
        "ESCROW_B2B_LIABILITY",
        AccountType::Liability,
        None,
        false,
    );
    ledger.create_account(
        chart.credit_facility_receivable,
        "CREDIT_FACILITY_RECEIVABLE",
        AccountType::Asset,
        None,
        false,
    );
    ledger.create_account(
        chart.credit_repayment_clearing,
        "CREDIT_REPAYMENT_CLEARING",
        AccountType::Asset,
        None,
        false,
    );
    ledger.create_account(
        chart.kra_tot_provision_liability,
        "KRA_TOT_PROVISION_LIABILITY",
        AccountType::Liability,
        None,
        false,
    );
    ledger.create_account(
        chart.platform_fee_revenue,
        "PLATFORM_FEE_REVENUE",
        AccountType::Revenue,
        None,
        false,
    );
    ledger.create_account(
        chart.mpesa_refund_payable,
        "MPESA_REFUND_PAYABLE",
        AccountType::Liability,
        None,
        false,
    );
    ledger.create_account(
        chart.producer_recall_liability,
        "PRODUCER_RECALL_LIABILITY",
        AccountType::Liability,
        None,
        false,
    );

    let duka_acc = Uuid::new_v4();
    let rider_acc = Uuid::new_v4();
    let producer_acc = Uuid::new_v4();
    ledger.create_account(duka_acc, "DUKA_PAYABLE_001", AccountType::Liability, None, false);
    ledger.create_account(rider_acc, "RIDER_PAYABLE_001", AccountType::Liability, None, false);
    ledger.create_account(
        producer_acc,
        "PRODUCER_SETTLEMENT_001",
        AccountType::Liability,
        None,
        true, // verified producer settlement account
    );

    (ledger, chart, duka_acc, rider_acc, producer_acc)
}

#[test]
fn test_double_entry_idempotency_and_merkle_tamper_detection() {
    let (mut ledger, chart, duka_acc, _, _) = setup_ledger_and_chart();
    let idem = Uuid::new_v4();

    // Reject unbalanced journal
    let unbalanced = ledger.commit_journal(JournalRequest {
        idempotency_key: Uuid::new_v4(),
        reference_type: "BAD".to_string(),
        reference_id: Uuid::new_v4(),
        postings: vec![
            Posting {
                account_id: chart.cash_mpesa_buy_goods,
                amount_cents: KesCents::from_i64(10_000),
            },
            Posting {
                account_id: duka_acc,
                amount_cents: KesCents::from_i64(-9_999),
            },
        ],
    });
    assert!(matches!(unbalanced, Err(LedgerError::UnbalancedJournal(_, 1))));

    // Reject zero posting
    let zero_post = ledger.commit_journal(JournalRequest {
        idempotency_key: Uuid::new_v4(),
        reference_type: "ZERO".to_string(),
        reference_id: Uuid::new_v4(),
        postings: vec![
            Posting {
                account_id: chart.cash_mpesa_buy_goods,
                amount_cents: KesCents::ZERO,
            },
            Posting {
                account_id: duka_acc,
                amount_cents: KesCents::ZERO,
            },
        ],
    });
    assert!(matches!(zero_post, Err(LedgerError::ZeroPosting)));

    // Commit valid entry + idempotent retry
    let req = JournalRequest {
        idempotency_key: idem,
        reference_type: "TEST_TX".to_string(),
        reference_id: Uuid::new_v4(),
        postings: vec![
            Posting {
                account_id: chart.cash_mpesa_buy_goods,
                amount_cents: KesCents::from_i64(25_000),
            },
            Posting {
                account_id: duka_acc,
                amount_cents: KesCents::from_i64(-25_000),
            },
        ],
    };
    let r1 = ledger.commit_journal(req.clone()).expect("commit 1");
    let r2 = ledger.commit_journal(req).expect("idempotent retry");
    assert_eq!(r1.journal_id, r2.journal_id);
    assert_eq!(
        ledger.account_balance(chart.cash_mpesa_buy_goods).unwrap(),
        KesCents::from_i64(25_000)
    );
    assert_eq!(ledger.total_balance_sum_i128(), 0);

    // Conflicting payload on same idempotency key fails with IdempotencyConflict
    let conflict = ledger.commit_journal(JournalRequest {
        idempotency_key: idem,
        reference_type: "TEST_TX".to_string(),
        reference_id: Uuid::new_v4(),
        postings: vec![
            Posting {
                account_id: chart.cash_mpesa_buy_goods,
                amount_cents: KesCents::from_i64(30_000),
            },
            Posting {
                account_id: duka_acc,
                amount_cents: KesCents::from_i64(-30_000),
            },
        ],
    });
    assert!(matches!(conflict, Err(LedgerError::IdempotencyConflict(_))));

    // Verify inclusion proof & full audit chain
    let proof = ledger
        .merkle_tree()
        .inclusion_proof(0, ledger.merkle_len())
        .expect("proof");
    MerkleAuditTree::verify_inclusion(
        &r1.leaf_hash,
        0,
        ledger.merkle_len(),
        &r1.merkle_root,
        &proof,
    )
    .expect("valid inclusion");
    ledger.verify_entire_audit_chain().expect("clean chain");

    // Historical tampering MUST be detected
    ledger.tamper_record_payload_for_test(0, 0x55);
    assert!(ledger.verify_entire_audit_chain().is_err());
}

#[test]
fn test_b2c_anti_subsidy_otp_splits_and_30m_dispute_reversal() {
    let (mut ledger, chart, duka_acc, rider_acc, producer_acc) = setup_ledger_and_chart();
    let retailer_id = Uuid::new_v4();
    let consumer_id = Uuid::new_v4();
    let producer_id = Uuid::new_v4();
    let b2b_order_id = Uuid::new_v4();

    // Create approved closed-loop facility (50% of KES 20,000 14d COGS = KES 10,000)
    let mut b2b = B2bOrder::new(
        &ledger,
        b2b_order_id,
        retailer_id,
        producer_id,
        producer_acc,
        KesCents::from_i64(500_000),
    )
    .unwrap();
    let mut fac = CreditFacility::open_closed_loop(
        &ledger,
        Uuid::new_v4(),
        retailer_id,
        "NDTCP-KE-01",
        b2b_order_id,
        producer_acc,
        KesCents::from_i64(500_000),
        KesCents::from_i64(1_000_000),
        5000, // 50% cap
        1500, // 15% split sweep
        KesCents::from_i64(50_000),
        "RATIBA-001",
        json!({"pos_velocity_14d": 0.45}),
        "Approved via 14-day POS velocity",
        "Imeidhinishwa kupitia mauzo ya siku 14",
        HitlReviewStatus::Approved,
    )
    .unwrap();
    b2b.lock_with_closed_loop_credit(&mut ledger, &chart, &fac, Uuid::new_v4())
        .unwrap();

    // Sub-KES 250 B2C basket: KES 150.00 (15,000 cents)
    let salt = [0x11u8; 16];
    let mut order = B2cOrder::new(
        Uuid::new_v4(),
        consumer_id,
        retailer_id,
        duka_acc,
        KesCents::from_i64(15_000),
        salt,
        "4821",
    )
    .unwrap();

    order
        .lock_mpesa_escrow(
            &mut ledger,
            &chart,
            Uuid::new_v4(),
            "UKE7778889",
            KesCents::from_i64(15_000),
        )
        .unwrap();
    order.mark_duka_packed().unwrap();

    // Solo dispatch MUST be blocked by Hard Anti-Subsidy Gate
    let solo_batch = DispatchBatchRef {
        batch_id: Uuid::new_v4(),
        rider_id: Uuid::new_v4(),
        drop_count: 1,
        is_micro_order_wave: false,
    };
    assert!(matches!(
        order.dispatch_with_batch(&solo_batch, rider_acc),
        Err(LedgerError::AntiSubsidyGateViolation(_))
    ));

    // Compound Mtaa Wave (>= 3 drops) succeeds
    let wave_batch = DispatchBatchRef {
        batch_id: Uuid::new_v4(),
        rider_id: Uuid::new_v4(),
        drop_count: 3,
        is_micro_order_wave: true,
    };
    order.dispatch_with_batch(&wave_batch, rider_acc).unwrap();

    let photo = sha256(b"doorstep-photo-bytes").unwrap();
    let t_deliv = Utc::now();

    // Wrong OTP fails
    assert!(matches!(
        order.verify_otp_and_settle(
            &mut ledger,
            &chart,
            Uuid::new_v4(),
            "0000",
            photo,
            t_deliv,
            1000,
            500,
            Some(&mut fac),
        ),
        Err(LedgerError::OtpVerificationFailed)
    ));

    // Valid OTP settles T+0 with 1.5% KRA TOT (225 cents) + 15% credit sweep (2250 cents)
    order
        .verify_otp_and_settle(
            &mut ledger,
            &chart,
            Uuid::new_v4(),
            "4821",
            photo,
            t_deliv,
            1000, // 10% rider
            500,  // 5% platform
            Some(&mut fac),
        )
        .unwrap();
    assert_eq!(order.state, B2cEscrowState::Settled);
    assert_eq!(
        ledger.account_balance(chart.kra_tot_provision_liability).unwrap(),
        KesCents::from_i64(-225)
    );
    assert_eq!(
        ledger.account_balance(chart.credit_repayment_clearing).unwrap(),
        KesCents::from_i64(-2_250)
    );
    assert_eq!(fac.repaid_cents, KesCents::from_i64(2_250));
    assert_eq!(ledger.total_balance_sum_i128(), 0);

    // 30-min dispute reversal within 20 minutes succeeds
    order
        .open_30m_dispute(t_deliv + Duration::minutes(20))
        .unwrap();
    order
        .approve_refund_reversal(&mut ledger, &chart, Uuid::new_v4(), false)
        .unwrap();
    assert_eq!(order.state, B2cEscrowState::Refunded);
    assert_eq!(
        ledger.account_balance(chart.mpesa_refund_payable).unwrap(),
        KesCents::from_i64(-15_000)
    );
    assert_eq!(ledger.total_balance_sum_i128(), 0);
    ledger.verify_entire_audit_chain().unwrap();
}

#[test]
fn test_b2b_closed_loop_dual_qr_and_ratiba_2100_eat() {
    let (mut ledger, chart, duka_acc, _, producer_acc) = setup_ledger_and_chart();
    let retailer_id = Uuid::new_v4();
    let producer_id = Uuid::new_v4();
    let b2b_id = Uuid::new_v4();

    // Zero cash disbursement: pointing credit at non-producer duka_acc MUST fail
    let cash_attempt = CreditFacility::open_closed_loop(
        &ledger,
        Uuid::new_v4(),
        retailer_id,
        "NDTCP-KE-01",
        b2b_id,
        duka_acc, // NOT a producer settlement account!
        KesCents::from_i64(100_000),
        KesCents::from_i64(500_000),
        5000,
        1200,
        KesCents::from_i64(10_000),
        "RATIBA-002",
        json!({"score": 0.9}),
        "Test",
        "Jaribio",
        HitlReviewStatus::Approved,
    );
    assert!(matches!(
        cash_attempt,
        Err(LedgerError::ClosedLoopCreditViolation(_))
    ));

    let mut b2b = B2bOrder::new(
        &ledger,
        b2b_id,
        retailer_id,
        producer_id,
        producer_acc,
        KesCents::from_i64(400_000),
    )
    .unwrap();

    let mut fac = CreditFacility::open_closed_loop(
        &ledger,
        Uuid::new_v4(),
        retailer_id,
        "NDTCP-KE-01",
        b2b_id,
        producer_acc,
        KesCents::from_i64(400_000),
        KesCents::from_i64(1_000_000),
        4000, // 40% cap -> max 400,000 cents
        1200, // 12% sweep
        KesCents::from_i64(40_000),
        "RATIBA-003",
        json!({"pos_velocity_14d": 0.62}),
        "Approved",
        "Imeidhinishwa",
        HitlReviewStatus::Approved,
    )
    .unwrap();

    b2b.lock_with_closed_loop_credit(&mut ledger, &chart, &fac, Uuid::new_v4())
        .unwrap();
    b2b.mark_in_transit().unwrap();

    let prod_kp = Ed25519Keypair::generate().unwrap();
    let ret_kp = Ed25519Keypair::generate().unwrap();
    let qr_payload = format!("B2B-INTAKE:{}:400000", b2b_id);
    let prod_sig = prod_kp
        .sign_manifest(ShopyManifestDomain::B2bQrChallenge, qr_payload.as_bytes())
        .unwrap();
    let mut ret_sig = ret_kp
        .sign_manifest(ShopyManifestDomain::B2bQrChallenge, qr_payload.as_bytes())
        .unwrap();

    // Tampered retailer QR signature MUST fail
    ret_sig[0] ^= 0xff;
    assert!(matches!(
        b2b.settle_dual_qr_handshake(
            &mut ledger,
            &chart,
            Uuid::new_v4(),
            qr_payload.as_bytes(),
            &prod_kp.pubkey,
            &prod_sig,
            &ret_kp.pubkey,
            &ret_sig,
        ),
        Err(LedgerError::SignatureInvalid)
    ));
    ret_sig[0] ^= 0xff;

    // Valid Dual QR-Handshake settles 100% into verified producer account
    b2b.settle_dual_qr_handshake(
        &mut ledger,
        &chart,
        Uuid::new_v4(),
        qr_payload.as_bytes(),
        &prod_kp.pubkey,
        &prod_sig,
        &ret_kp.pubkey,
        &ret_sig,
    )
    .unwrap();
    assert_eq!(b2b.state, B2bEscrowState::Settled);
    assert_eq!(
        ledger.account_balance(producer_acc).unwrap(),
        KesCents::from_i64(-400_000)
    );
    assert_eq!(ledger.total_balance_sum_i128(), 0);

    // 9:00 PM EAT (18:00 UTC) Ratiba standing order check
    let before_2100_eat = Utc.with_ymd_and_hms(2026, 12, 1, 17, 59, 0).unwrap();
    assert!(fac
        .compute_ratiba_2100_eat_sweep(before_2100_eat, KesCents::from_i64(15_000))
        .is_err());

    let at_2100_eat = Utc.with_ymd_and_hms(2026, 12, 1, 18, 0, 0).unwrap();
    let sweep = fac
        .compute_ratiba_2100_eat_sweep(at_2100_eat, KesCents::from_i64(15_000))
        .unwrap();
    assert_eq!(sweep, KesCents::from_i64(25_000)); // 40,000 target - 15,000 intraday = 25,000
    fac.record_repayment(sweep).unwrap();
    assert_eq!(fac.outstanding_cents().unwrap(), KesCents::from_i64(375_000));
}

#[tokio::test]
async fn test_live_postgres_serializable_persistence_when_configured() {
    let Ok(db_url) = std::env::var("DATABASE_URL") else {
        return; // Skip only when DATABASE_URL is absent; always tested explicitly in Phase 4A run
    };
    let pool = sqlx::PgPool::connect(&db_url)
        .await
        .expect("connect to Phase 3 Postgres 17");
    let repo = PgLedgerRepository::new(pool);

    let (mut ledger, chart, duka_acc, _, _) = setup_ledger_and_chart();
    let mut tx = repo
        .begin_serializable_for_retailer(None, "ledger_engine")
        .await
        .expect("begin serializable tx");

    PgLedgerRepository::ensure_account(
        &mut tx,
        chart.cash_mpesa_buy_goods,
        &format!("CASH_{}", chart.cash_mpesa_buy_goods),
        AccountType::Asset,
        None,
        false,
    )
    .await
    .unwrap();
    PgLedgerRepository::ensure_account(
        &mut tx,
        duka_acc,
        &format!("DUKA_{}", duka_acc),
        AccountType::Liability,
        None,
        false,
    )
    .await
    .unwrap();

    let receipt = ledger
        .commit_journal(JournalRequest {
            idempotency_key: Uuid::new_v4(),
            reference_type: "PG_LIVE_TEST".to_string(),
            reference_id: Uuid::new_v4(),
            postings: vec![
                Posting {
                    account_id: chart.cash_mpesa_buy_goods,
                    amount_cents: KesCents::from_i64(32_500),
                },
                Posting {
                    account_id: duka_acc,
                    amount_cents: KesCents::from_i64(-32_500),
                },
            ],
        })
        .unwrap();

    PgLedgerRepository::persist_journal_and_merkle(
        &mut tx,
        &receipt,
        "PG_LIVE_TEST",
        Uuid::new_v4(),
    )
    .await
    .expect("persist balanced journal + merkle leaf");

    // Verify RLS isolation via SQLx repository session scoping
    let rival_duka = Uuid::parse_str("44444444-4444-4444-8444-444444444402").unwrap();
    let self_duka = Uuid::parse_str("44444444-4444-4444-8444-444444444401").unwrap();
    let visible_rival = repo
        .count_visible_inventory_rows_as_retailer(self_duka, rival_duka)
        .await
        .expect("query under shopy_retailer_app RLS");
    assert_eq!(visible_rival, 0);

    // Rollback test transaction so DB stays clean after verifying live constraints
    tx.rollback().await.unwrap();
}

proptest! {
    #![proptest_config(ProptestConfig::with_cases(512))]

    #[test]
    fn prop_hamilton_split_conserves_every_cent(
        total in 1i64..=1_000_000_000i64,
        w1 in 0u32..=5000u32,
        w2 in 0u32..=3000u32,
        w3 in 0u32..=2000u32,
    ) {
        let w4 = (BPS_DENOMINATOR as u32) - (w1 + w2 + w3);
        let specs = [
            BpsSplitSpec { key: 0u8, bps: w1 },
            BpsSplitSpec { key: 1u8, bps: w2 },
            BpsSplitSpec { key: 2u8, bps: w3 },
            BpsSplitSpec { key: 3u8, bps: w4 },
        ];
        let allocated = allocate_bps_splits(KesCents::from_i64(total), &specs).unwrap();
        let sum: i128 = allocated.iter().map(|(_, amt)| amt.as_i64() as i128).sum();
        prop_assert_eq!(sum, total as i128);
        for (idx, (_, amt)) in allocated.iter().enumerate() {
            let s = amt.as_i64();
            prop_assert!(s >= 0);
            let num = (total as i128) * (specs[idx].bps as i128);
            let floor = num / BPS_DENOMINATOR;
            let ceil = (num + BPS_DENOMINATOR - 1) / BPS_DENOMINATOR;
            prop_assert!((s as i128) >= floor && (s as i128) <= ceil);
        }
    }

    #[test]
    fn prop_randomized_escrow_sequences_conserve_money_and_merkle(
        orders in prop::collection::vec(
            (100i64..=500_000i64, 1u32..=6u32, any::<bool>(), 1200u32..=1500u32),
            1..20
        )
    ) {
        let (mut ledger, chart, duka_acc, rider_acc, producer_acc) = setup_ledger_and_chart();
        let retailer_id = Uuid::new_v4();
        let consumer_id = Uuid::new_v4();
        let producer_id = Uuid::new_v4();

        // Open a randomized closed-loop credit facility
        let b2b_id = Uuid::new_v4();
        let mut b2b = B2bOrder::new(
            &ledger,
            b2b_id,
            retailer_id,
            producer_id,
            producer_acc,
            KesCents::from_i64(2_000_000),
        ).unwrap();
        let mut fac = CreditFacility::open_closed_loop(
            &ledger,
            Uuid::new_v4(),
            retailer_id,
            "NDTCP-PROP",
            b2b_id,
            producer_acc,
            KesCents::from_i64(2_000_000),
            KesCents::from_i64(5_000_000),
            4500,
            orders[0].3,
            KesCents::from_i64(100_000),
            "RATIBA-PROP",
            json!({"prop": 1}),
            "Approved",
            "Imeidhinishwa",
            HitlReviewStatus::Approved,
        ).unwrap();
        b2b.lock_with_closed_loop_credit(&mut ledger, &chart, &fac, Uuid::new_v4()).unwrap();

        let base_time = Utc::now();
        for (idx, (cents, drops, dispute_refund, _)) in orders.into_iter().enumerate() {
            let salt = [idx as u8; 16];
            let mut b2c = B2cOrder::new(
                Uuid::new_v4(),
                consumer_id,
                retailer_id,
                duka_acc,
                KesCents::from_i64(cents),
                salt,
                "1234",
            ).unwrap();

            b2c.lock_mpesa_escrow(
                &mut ledger,
                &chart,
                Uuid::new_v4(),
                format!("MPESA-{}", idx),
                KesCents::from_i64(cents),
            ).unwrap();

            let batch = DispatchBatchRef {
                batch_id: Uuid::new_v4(),
                rider_id: Uuid::new_v4(),
                drop_count: drops,
                is_micro_order_wave: drops >= 3,
            };

            let disp = b2c.dispatch_with_batch(&batch, rider_acc);
            if cents < 25_000 && drops < 3 {
                prop_assert!(matches!(disp, Err(LedgerError::AntiSubsidyGateViolation(_))));
                prop_assert_eq!(ledger.total_balance_sum_i128(), 0);
                continue;
            }
            disp.unwrap();

            let photo = sha256(b"prop-photo").unwrap();
            b2c.verify_otp_and_settle(
                &mut ledger,
                &chart,
                Uuid::new_v4(),
                "1234",
                photo,
                base_time,
                800,
                400,
                Some(&mut fac),
            ).unwrap();

            if dispute_refund {
                b2c.open_30m_dispute(base_time + Duration::minutes(10)).unwrap();
                b2c.approve_refund_reversal(&mut ledger, &chart, Uuid::new_v4(), false).unwrap();
            }

            prop_assert_eq!(ledger.total_balance_sum_i128(), 0);
            prop_assert!(fac.repaid_cents <= fac.principal_cents);
        }

        prop_assert_eq!(ledger.total_balance_sum_i128(), 0);
        prop_assert!(ledger.verify_entire_audit_chain().is_ok());
    }
}
