// Package economy defines DOA4 Online's fresh default shop/customization
// blobs (matching Function_824BB948), bounded zlib helpers, Option A migration
// cash caps, and buy/milestone/lobby-bit validators.
package economy

import (
	"bytes"
	"compress/zlib"
	"encoding/binary"
	"fmt"
	"io"
	"math"
	"math/bits"
	"slices"
)

const (
	// OwnedSize is the byte length of DAT_830f5228 + 0x0C80..+0x2CC3.
	OwnedSize = 0x2044
	// EquipSize is the byte length of DAT_830f5228 + 0x0000..+0x0C7F.
	EquipSize = 0x0C80
	// LobbyMaskOffset is the big-endian uint32 lobby bitmask offset inside owned
	// (DAT_830f5228 + 0x2CA0, bits 1..10).
	LobbyMaskOffset = 0x2020

	// MaxZackCash is DOA4's Zack Cash balance ceiling (999,999,999).
	MaxZackCash = 999_999_999
	// DefaultNewCash is DOA4's fresh-profile starting Zack Cash (Function_824BB948).
	DefaultNewCash = 10_000
	// MaxBuyNewBits bounds the newly set bits allowed in a single buy or milestone claim.
	MaxBuyNewBits = 32
	// MaxAvatarPresentNewBits bounds the newly set bits allowed in a single avatar present claim.
	MaxAvatarPresentNewBits = 64
	// MaxMigrationPlaytimeSec caps migrated online playtime (50 hours).
	MaxMigrationPlaytimeSec = 180_000
	// MaxMigrationCashCap caps migrated Zack Cash for pre-rollout accounts.
	MaxMigrationCashCap = 250_000

	// MinLobbyId and MaxLobbyId bound purchasable/grantable lobby bits (1..10) in +0x2020.
	MinLobbyId = 1
	MaxLobbyId = 10
	// AllLobbiesMask selects lobby bits 1..10 inside the BE uint32 at LobbyMaskOffset.
	AllLobbiesMask uint32 = 0x7FE
)

// DefaultOwned returns a fresh copy of Function_824BB948's default owned bitsets
// (DAT_830f5228 + 0x0C80..+0x2CC3, 0x2044 bytes).
func DefaultOwned() []byte {
	b := make([]byte, OwnedSize)
	binary.BigEndian.PutUint32(b[0x0000:0x0004], 0x04000001)
	binary.BigEndian.PutUint32(b[0x0040:0x0044], 0x00000080)
	b[0x2040] = 1
	return b
}

// DefaultEquip returns a fresh copy of Function_824BB948's default customization
// and equipped-lobby slots (DAT_830f5228 + 0x0000..+0x0C7F, 0x0C80 bytes).
func DefaultEquip() []byte {
	b := make([]byte, EquipSize)
	binary.BigEndian.PutUint16(b[0x0000:0x0002], 0x001A)
	for i := 0; i < 255; i++ {
		b[0x0004+i*12] = byte(i)
	}
	b[0x0C04] = 9
	for k := 0; k < 30; k++ {
		binary.BigEndian.PutUint16(b[0x0C08+k*4:0x0C08+k*4+2], 0xFFFF)
	}
	return b
}

// Compress zlib-compresses raw into an RFC 1950 stream.
func Compress(raw []byte) ([]byte, error) {
	var buf bytes.Buffer
	zw := zlib.NewWriter(&buf)
	if _, err := zw.Write(raw); err != nil {
		_ = zw.Close()
		return nil, err
	}
	if err := zw.Close(); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}

// DecompressExact decompresses a zlib stream, bounding reads to wantLen+1 bytes
// so oversized streams or decompression bombs fail without large allocations.
// Both exact output length and the zlib Adler-32 trailer are verified.
func DecompressExact(z []byte, wantLen int) ([]byte, error) {
	if wantLen < 0 || wantLen == math.MaxInt {
		return nil, fmt.Errorf("economy: invalid target length %d", wantLen)
	}
	zr, err := zlib.NewReader(bytes.NewReader(z))
	if err != nil {
		return nil, err
	}
	defer zr.Close()

	out, err := io.ReadAll(io.LimitReader(zr, int64(wantLen)+1))
	if err != nil {
		return nil, err
	}
	if len(out) > wantLen {
		return nil, fmt.Errorf("economy: decompressed stream exceeds %d bytes", wantLen)
	}
	if err := zr.Close(); err != nil {
		return nil, err
	}
	if len(out) != wantLen {
		return nil, fmt.Errorf("economy: decompressed %d bytes, want %d", len(out), wantLen)
	}
	return out, nil
}

// MigrationCashCap returns the Option A Zack Cash ceiling for a pre-rollout
// player with serverWins recorded wins, clamped to [25_000, MaxMigrationCashCap].
func MigrationCashCap(serverWins int64) uint64 {
	const (
		baseCap = 25_000
		perWin  = 2_000
	)
	if serverWins <= 0 {
		return baseCap
	}
	const maxCapWins = (MaxMigrationCashCap - baseCap) / perWin
	if serverWins > maxCapWins {
		return MaxMigrationCashCap
	}
	return uint64(baseCap) + uint64(serverWins)*perWin
}

// LobbyMask returns the owned lobby bitmask (bits 1..10) at LobbyMaskOffset.
func LobbyMask(owned []byte) (uint32, error) {
	if len(owned) != OwnedSize {
		return 0, fmt.Errorf("economy: owned length %d, want %d", len(owned), OwnedSize)
	}
	return binary.BigEndian.Uint32(owned[LobbyMaskOffset:LobbyMaskOffset+4]) & AllLobbiesMask, nil
}

// HasAnyLobby reports whether owned holds a valid OwnedSize buffer with any lobby bit (1..10) set.
func HasAnyLobby(owned []byte) bool {
	mask, err := LobbyMask(owned)
	return err == nil && mask != 0
}

// GrantLobbyBit returns a copy of owned with bit lobbyId (1..10) set at LobbyMaskOffset.
func GrantLobbyBit(owned []byte, lobbyId uint8) ([]byte, error) {
	if len(owned) != OwnedSize {
		return nil, fmt.Errorf("economy: owned length %d, want %d", len(owned), OwnedSize)
	}
	if lobbyId < MinLobbyId || lobbyId > MaxLobbyId {
		return nil, fmt.Errorf("economy: lobbyId %d out of range [%d, %d]", lobbyId, MinLobbyId, MaxLobbyId)
	}
	out := slices.Clone(owned)
	mask := binary.BigEndian.Uint32(out[LobbyMaskOffset : LobbyMaskOffset+4])
	mask |= uint32(1) << lobbyId
	binary.BigEndian.PutUint32(out[LobbyMaskOffset:LobbyMaskOffset+4], mask)
	return out, nil
}

func diffOwnedBits(oldOwned, newOwned []byte) (int, error) {
	if len(oldOwned) != OwnedSize {
		return 0, fmt.Errorf("economy: oldOwned length %d, want %d", len(oldOwned), OwnedSize)
	}
	if len(newOwned) != OwnedSize {
		return 0, fmt.Errorf("economy: newOwned length %d, want %d", len(newOwned), OwnedSize)
	}
	added := 0
	for i := 0; i < OwnedSize; i++ {
		if oldOwned[i]&^newOwned[i] != 0 {
			return 0, fmt.Errorf("economy: owned bit cleared at offset %#04x", i)
		}
		added += bits.OnesCount8(newOwned[i] &^ oldOwned[i])
	}
	if added > MaxBuyNewBits {
		return 0, fmt.Errorf("economy: %d newly set bits exceeds max %d", added, MaxBuyNewBits)
	}
	return added, nil
}

// ValidateBuy validates a Zack Shop purchase (or fresh-profile free starter lobby)
// transition from oldOwned to newOwned and returns the resulting Zack Cash balance.
func ValidateBuy(oldOwned, newOwned []byte, balance, cost uint64, isFreeStarter bool) (uint64, error) {
	added, err := diffOwnedBits(oldOwned, newOwned)
	if err != nil {
		return 0, err
	}
	if isFreeStarter {
		if cost != 0 {
			return 0, fmt.Errorf("economy: free starter purchase must have cost 0, got %d", cost)
		}
		oldMask, _ := LobbyMask(oldOwned)
		if oldMask != 0 {
			return 0, fmt.Errorf("economy: free starter rejected because a lobby is already owned")
		}
		newMask, _ := LobbyMask(newOwned)
		if added != 1 || bits.OnesCount32(newMask&^oldMask) != 1 {
			return 0, fmt.Errorf("economy: free starter must set exactly one lobby bit 1..10")
		}
		return balance, nil
	}

	if cost == 0 {
		return 0, fmt.Errorf("economy: non-starter purchase requires cost > 0")
	}
	if cost > balance {
		return 0, fmt.Errorf("economy: insufficient balance %d for cost %d", balance, cost)
	}
	return balance - cost, nil
}

// ValidateMilestone validates a playtime milestone claim against thresholds and
// returns the highest crossed threshold above milestoneSec.
func ValidateMilestone(oldOwned, newOwned []byte, playtimeSec, milestoneSec uint64, thresholds []uint64) (uint64, error) {
	if len(thresholds) == 0 {
		return 0, fmt.Errorf("economy: milestone thresholds not configured")
	}
	if _, err := diffOwnedBits(oldOwned, newOwned); err != nil {
		return 0, err
	}
	var nextMilestone uint64
	for _, t := range thresholds {
		if t > milestoneSec && t <= playtimeSec && t > nextMilestone {
			nextMilestone = t
		}
	}
	if nextMilestone == 0 {
		return 0, fmt.Errorf("economy: no milestone eligible at playtime %d (last %d)", playtimeSec, milestoneSec)
	}
	return nextMilestone, nil
}

// ValidateAvatarPresent validates an avatar-present promo owned-bitset diff.
// Only avatarTypeBits (0x0000..0x001F), variantBits (0x0020..0x101F), and
// starter human clothing bits (0x1022..0x1023, only when at least one human
// avatar type bit 2..5 in the first BE uint32 is newly set) may gain bits.
// Lobby bits (0x2020..0x203F), TV flags (0x2040..0x2043), and all other
// itemBits must remain unchanged, no bits may be cleared, at least one avatar
// or variant bit must be newly set, and total newly set bits must be at most
// MaxAvatarPresentNewBits (64).
func ValidateAvatarPresent(oldOwned, newOwned []byte) error {
	if len(oldOwned) != OwnedSize {
		return fmt.Errorf("economy: oldOwned length %d, want %d", len(oldOwned), OwnedSize)
	}
	if len(newOwned) != OwnedSize {
		return fmt.Errorf("economy: newOwned length %d, want %d", len(newOwned), OwnedSize)
	}
	newHumanType := (newOwned[0x0003]&^oldOwned[0x0003])&0x3C != 0
	avatarAdded := 0
	totalAdded := 0
	for i := 0; i < OwnedSize; i++ {
		if oldOwned[i]&^newOwned[i] != 0 {
			return fmt.Errorf("economy: owned bit cleared at offset %#04x", i)
		}
		addedByte := newOwned[i] &^ oldOwned[i]
		if addedByte == 0 {
			continue
		}
		n := bits.OnesCount8(addedByte)
		switch {
		case i < 0x1020:
			avatarAdded += n
			totalAdded += n
		case i == 0x1022 || i == 0x1023:
			if !newHumanType {
				return fmt.Errorf("economy: starter item bit at offset %#04x requires a newly unlocked human avatar", i)
			}
			totalAdded += n
		default:
			return fmt.Errorf("economy: forbidden owned bit set at offset %#04x", i)
		}
	}
	if avatarAdded == 0 {
		return fmt.Errorf("economy: avatar present must unlock at least one avatar or variant bit")
	}
	if totalAdded > MaxAvatarPresentNewBits {
		return fmt.Errorf("economy: %d newly set bits exceeds max %d", totalAdded, MaxAvatarPresentNewBits)
	}
	return nil
}
