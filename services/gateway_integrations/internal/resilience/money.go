package resilience

import (
	"errors"
	"fmt"
	"strconv"
	"strings"
)

// KesCents represents currency strictly in 64-bit integer hundredths of KES (cents).
// 1.00 KES = 100 cents. Floating-point arithmetic is strictly prohibited.
type KesCents = int64

var (
	ErrInvalidMoneyFormat = errors.New("invalid KES monetary amount")
	ErrMoneyOverflow      = errors.New("KES integer-cent arithmetic overflow")
)

// ParseDarajaAmountToCents parses a decimal string (e.g. "250", "250.5", "250.00")
// into exact 64-bit integer KES cents without ever using floating-point math.
func ParseDarajaAmountToCents(raw string) (KesCents, error) {
	s := strings.TrimSpace(raw)
	if s == "" || strings.HasPrefix(s, "-") || strings.HasPrefix(s, "+") {
		return 0, fmt.Errorf("%w: %q", ErrInvalidMoneyFormat, raw)
	}

	parts := strings.Split(s, ".")
	if len(parts) > 2 {
		return 0, fmt.Errorf("%w: %q", ErrInvalidMoneyFormat, raw)
	}

	wholeStr := parts[0]
	if wholeStr == "" {
		return 0, fmt.Errorf("%w: %q", ErrInvalidMoneyFormat, raw)
	}
	for i := 0; i < len(wholeStr); i++ {
		if wholeStr[i] < '0' || wholeStr[i] > '9' {
			return 0, fmt.Errorf("%w: %q", ErrInvalidMoneyFormat, raw)
		}
	}

	whole, err := strconv.ParseInt(wholeStr, 10, 64)
	if err != nil {
		return 0, fmt.Errorf("%w: %v", ErrMoneyOverflow, err)
	}

	var frac int64
	if len(parts) == 2 {
		fracStr := parts[1]
		if len(fracStr) == 0 || len(fracStr) > 2 {
			return 0, fmt.Errorf("%w: expected 1 or 2 decimal places in %q", ErrInvalidMoneyFormat, raw)
		}
		for i := 0; i < len(fracStr); i++ {
			if fracStr[i] < '0' || fracStr[i] > '9' {
				return 0, fmt.Errorf("%w: %q", ErrInvalidMoneyFormat, raw)
			}
		}
		val, err := strconv.ParseInt(fracStr, 10, 64)
		if err != nil {
			return 0, fmt.Errorf("%w: %v", ErrInvalidMoneyFormat, err)
		}
		if len(fracStr) == 1 {
			val *= 10
		}
		frac = val
	}

	const maxSafeWhole = (1<<63 - 1 - 99) / 100
	if whole > maxSafeWhole {
		return 0, ErrMoneyOverflow
	}
	return whole*100 + frac, nil
}

// FormatCentsAsKESString formats exact integer KES cents as "250.00" without floats.
func FormatCentsAsKESString(cents KesCents) string {
	sign := ""
	abs := cents
	if abs < 0 {
		sign = "-"
		abs = -abs
	}
	return fmt.Sprintf("%s%d.%02d", sign, abs/100, abs%100)
}

// FormatCentsAsWholeKESForDaraja formats integer cents for Daraja STK/B2C integer shilling fields
// when whole-shilling truncation is required, rejecting sub-shilling non-zero amounts unless exact.
func ComputeBpsFloor(amountCents KesCents, bps int64) (KesCents, error) {
	if amountCents < 0 || bps < 0 || bps > 10000 {
		return 0, ErrInvalidMoneyFormat
	}
	if amountCents > (1<<62)/10000 {
		return 0, ErrMoneyOverflow
	}
	return (amountCents * bps) / 10000, nil
}
