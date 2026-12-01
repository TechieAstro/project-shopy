use thiserror::Error;

#[derive(Debug, Error)]
pub enum RoutingError {
    #[error("simd_math FFI error (code {0})")]
    SimdFfi(i32),

    #[error("invalid routing input: {0}")]
    InvalidInput(String),

    #[error("inconsistent road graph: {0}")]
    GraphError(String),

    #[error("hard anti-subsidy micro-order gate violation: {0}")]
    AntiSubsidyGate(String),

    #[error("CVRPTW-SoC constraint violation: {0}")]
    InfeasibleRoute(String),
}

pub type Result<T> = std::result::Result<T, RoutingError>;
