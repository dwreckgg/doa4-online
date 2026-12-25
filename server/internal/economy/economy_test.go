package economy

import (
	"bytes"
	"compress/zlib"
	"encoding/binary"
	"math"
	"runtime"
	"testing"
)

func mustCompressRaw(t *testing.T, raw []byte) []byte {
	t.Helper()
	var buf bytes.Buffer
	zw := zlib.NewWriter(&buf)
	if _, err := zw.Write(raw); err != nil {
		t.Fatalf("zlib write: %v", err)
	}
	if err := zw.Close(); err != nil {
		t.Fatalf("zlib close: %v", err)
	}
	return buf.Bytes()
}

func TestConstants(t *testing.T) {
	if OwnedSize != 0x2044 {
		t.Fatalf("OwnedSize = %#x, want 0x2044", OwnedSize)
	}
	if EquipSize != 0x0C80 {
		t.Fatalf("EquipSize = %#x, want 0x0C80", EquipSize)
	}
	if LobbyMaskOffset != 0x2020 {
		t.Fatalf("LobbyMaskOffset = %#x, want 0x2020", LobbyMaskOffset)
	}
	if MaxZackCash != 999_999_999 {
		t.Fatalf("MaxZackCash = %d, want 999999999", MaxZackCash)
	}
	if DefaultNewCash != 10_000 {
		t.Fatalf("DefaultNewCash = %d, want 10000", DefaultNewCash)
	}
	if MaxBuyNewBits != 32 {
		t.Fatalf("MaxBuyNewBits = %d, want 32", MaxBuyNewBits)
	}
	if MaxMigrationPlaytimeSec != 180_000 {
		t.Fatalf("MaxMigrationPlaytimeSec = %d, want 180000", MaxMigrationPlaytimeSec)
	}
	if MaxMigrationCashCap != 250_000 {
		t.Fatalf("MaxMigrationCashCap = %d, want 250000", MaxMigrationCashCap)
	}
}

func TestDefaultsMatch824BB948(t *testing.T) {
	owned := DefaultOwned()
	if len(owned) != OwnedSize {
		t.Fatalf("len(DefaultOwned()) = %#x, want %#x", len(owned), OwnedSize)
	}
	if got := binary.BigEndian.Uint32(owned[0x0000:0x0004]); got != 0x04000001 {
		t.Fatalf("owned[+0x0000] BE u32 = %#08x, want 0x04000001", got)
	}
	if got := binary.BigEndian.Uint32(owned[0x0040:0x0044]); got != 0x00000080 {
		t.Fatalf("owned[+0x0040] BE u32 = %#08x, want 0x00000080", got)
	}
	if got := owned[0x2040]; got != 1 {
		t.Fatalf("owned[+0x2040] = %d, want 1", got)
	}
	if HasAnyLobby(owned) {
		t.Fatal("HasAnyLobby(DefaultOwned()) = true, want false")
	}
	mask, err := LobbyMask(owned)
	if err != nil {
		t.Fatalf("LobbyMask(DefaultOwned()) unexpected error: %v", err)
	}
	if mask != 0 {
		t.Fatalf("LobbyMask(DefaultOwned()) = %#x, want 0", mask)
	}
	for i, b := range owned {
		switch {
		case i >= 0x0000 && i < 0x0004:
		case i >= 0x0040 && i < 0x0044:
		case i == 0x2040:
		default:
			if b != 0 {
				t.Fatalf("owned[+%#04x] = %#02x, want 0x00", i, b)
			}
		}
	}

	// Returned slice must be independent on each call.
	owned[0x2000] = 0xAA
	if DefaultOwned()[0x2000] != 0 {
		t.Fatal("mutating DefaultOwned() affected subsequent call")
	}

	equip := DefaultEquip()
	if len(equip) != EquipSize {
		t.Fatalf("len(DefaultEquip()) = %#x, want %#x", len(equip), EquipSize)
	}
	if got := binary.BigEndian.Uint16(equip[0x0000:0x0002]); got != 0x001A {
		t.Fatalf("equip[+0x0000] BE u16 = %#04x, want 0x001A", got)
	}
	if equip[0x0002] != 0 || equip[0x0003] != 0 {
		t.Fatalf("equip[+0x0002..+0x0003] = %x, want 0000", equip[0x0002:0x0004])
	}
	for i := 0; i < 255; i++ {
		off := 0x0004 + i*12
		if equip[off] != byte(i) {
			t.Fatalf("avatar[%d] at +%#04x = %d, want %d", i, off, equip[off], i)
		}
		for j := 1; j < 12; j++ {
			if equip[off+j] != 0 {
				t.Fatalf("avatar[%d]+%d at +%#04x = %#02x, want 0x00", i, j, off+j, equip[off+j])
			}
		}
	}
	for off := 0x0BF8; off < 0x0C04; off++ {
		if equip[off] != 0 {
			t.Fatalf("equip[+%#04x] = %#02x, want 0x00", off, equip[off])
		}
	}
	if equip[0x0C04] != 9 {
		t.Fatalf("equip[+0x0C04] = %d, want 9", equip[0x0C04])
	}
	for off := 0x0C05; off < 0x0C08; off++ {
		if equip[off] != 0 {
			t.Fatalf("equip[+%#04x] = %#02x, want 0x00", off, equip[off])
		}
	}
	for k := 0; k < 30; k++ {
		off := 0x0C08 + k*4
		if got := binary.BigEndian.Uint16(equip[off : off+2]); got != 0xFFFF {
			t.Fatalf("lobbySlot[%d] at +%#04x = %#04x, want 0xFFFF", k, off, got)
		}
		if equip[off+2] != 0 || equip[off+3] != 0 {
			t.Fatalf("lobbySlot[%d] pad at +%#04x = %x, want 0000", k, off+2, equip[off+2:off+4])
		}
	}

	equip[0] = 0
	if binary.BigEndian.Uint16(DefaultEquip()[0:2]) != 0x001A {
		t.Fatal("mutating DefaultEquip() affected subsequent call")
	}
}

func TestCompressAndDecompressExactRoundTrip(t *testing.T) {
	for _, tc := range []struct {
		name    string
		raw     []byte
		wantLen int
	}{
		{name: "DefaultOwned", raw: DefaultOwned(), wantLen: OwnedSize},
		{name: "DefaultEquip", raw: DefaultEquip(), wantLen: EquipSize},
		{name: "Empty", raw: []byte{}, wantLen: 0},
	} {
		t.Run(tc.name, func(t *testing.T) {
			z, err := Compress(tc.raw)
			if err != nil {
				t.Fatalf("Compress: %v", err)
			}
			got, err := DecompressExact(z, tc.wantLen)
			if err != nil {
				t.Fatalf("DecompressExact: %v", err)
			}
			if !bytes.Equal(got, tc.raw) {
				t.Fatalf("round-trip mismatch: got len %d, want len %d", len(got), len(tc.raw))
			}
		})
	}
}

func TestDecompressExactRejectsBombAndWrongSize(t *testing.T) {
	bomb := mustCompressRaw(t, make([]byte, 1<<20))

	var mBefore, mAfter runtime.MemStats
	runtime.ReadMemStats(&mBefore)
	_, err := DecompressExact(bomb, OwnedSize)
	runtime.ReadMemStats(&mAfter)
	if err == nil {
		t.Fatal("DecompressExact(1MiB bomb, OwnedSize) succeeded, want error")
	}
	if allocBytes := mAfter.TotalAlloc - mBefore.TotalAlloc; allocBytes >= 256*1024 {
		t.Fatalf("DecompressExact(1MiB bomb) allocated %d bytes, want < 262144", allocBytes)
	}

	shortZ := mustCompressRaw(t, make([]byte, OwnedSize-1))
	if _, err := DecompressExact(shortZ, OwnedSize); err == nil {
		t.Fatal("DecompressExact(OwnedSize-1, OwnedSize) succeeded, want error")
	}

	longZ := mustCompressRaw(t, make([]byte, OwnedSize+1))
	if _, err := DecompressExact(longZ, OwnedSize); err == nil {
		t.Fatal("DecompressExact(OwnedSize+1, OwnedSize) succeeded, want error")
	}

	validZ, err := Compress(DefaultOwned())
	if err != nil {
		t.Fatalf("Compress: %v", err)
	}
	badChecksum := append([]byte(nil), validZ...)
	badChecksum[len(badChecksum)-1] ^= 0xFF
	if _, err := DecompressExact(badChecksum, OwnedSize); err == nil {
		t.Fatal("DecompressExact with corrupted Adler-32 trailer succeeded, want error")
	}

	truncated := validZ[:len(validZ)-2]
	if _, err := DecompressExact(truncated, OwnedSize); err == nil {
		t.Fatal("DecompressExact with truncated stream succeeded, want error")
	}

	if _, err := DecompressExact([]byte{}, OwnedSize); err == nil {
		t.Fatal("DecompressExact(empty, OwnedSize) succeeded, want error")
	}
	if _, err := DecompressExact(validZ, -1); err == nil {
		t.Fatal("DecompressExact(valid, -1) succeeded, want error")
	}
}

func TestMigrationCashCap(t *testing.T) {
	cases := []struct {
		wins int64
		want uint64
	}{
		{wins: 0, want: 25_000},
		{wins: -5, want: 25_000},
		{wins: -1000, want: 25_000},
		{wins: math.MinInt64, want: 25_000},
		{wins: 20, want: 65_000},
		{wins: 112, want: 249_000},
		{wins: 113, want: 250_000},
		{wins: 200, want: 250_000},
		{wins: math.MaxInt64, want: 250_000},
	}
	for _, tc := range cases {
		if got := MigrationCashCap(tc.wins); got != tc.want {
			t.Errorf("MigrationCashCap(%d) = %d, want %d", tc.wins, got, tc.want)
		}
	}
}

func TestGrantLobbyBitAndLobbyMask(t *testing.T) {
	base := DefaultOwned()
	got, err := GrantLobbyBit(base, 8)
	if err != nil {
		t.Fatalf("GrantLobbyBit(8): %v", err)
	}
	if HasAnyLobby(base) {
		t.Fatal("GrantLobbyBit mutated caller input slice")
	}
	if !HasAnyLobby(got) {
		t.Fatal("HasAnyLobby after GrantLobbyBit(8) = false, want true")
	}
	rawMask := binary.BigEndian.Uint32(got[LobbyMaskOffset : LobbyMaskOffset+4])
	if rawMask != 1<<8 {
		t.Fatalf("owned[+0x2020] BE u32 = %#08x, want %#08x", rawMask, uint32(1<<8))
	}
	mask, err := LobbyMask(got)
	if err != nil {
		t.Fatalf("LobbyMask: %v", err)
	}
	if mask != 1<<8 {
		t.Fatalf("LobbyMask = %#x, want %#x", mask, uint32(1<<8))
	}

	// Granting lobby 1 and lobby 10 and verifying idempotence.
	got, err = GrantLobbyBit(got, 1)
	if err != nil {
		t.Fatalf("GrantLobbyBit(1): %v", err)
	}
	got, err = GrantLobbyBit(got, 10)
	if err != nil {
		t.Fatalf("GrantLobbyBit(10): %v", err)
	}
	gotAgain, err := GrantLobbyBit(got, 8)
	if err != nil {
		t.Fatalf("GrantLobbyBit(8) idempotent: %v", err)
	}
	if !bytes.Equal(got, gotAgain) {
		t.Fatal("GrantLobbyBit(8) on already-owned lobby modified bytes")
	}
	mask, err = LobbyMask(got)
	if err != nil {
		t.Fatalf("LobbyMask multi: %v", err)
	}
	wantMulti := uint32((1 << 1) | (1 << 8) | (1 << 10))
	if mask != wantMulti {
		t.Fatalf("LobbyMask = %#x, want %#x", mask, wantMulti)
	}

	// Out-of-range lobby IDs rejected.
	for _, id := range []uint8{0, 11, 255} {
		if _, err := GrantLobbyBit(base, id); err == nil {
			t.Errorf("GrantLobbyBit(%d) succeeded, want error", id)
		}
	}

	// Wrong-length owned slice handling.
	if _, err := GrantLobbyBit(make([]byte, OwnedSize-1), 1); err == nil {
		t.Error("GrantLobbyBit short slice succeeded, want error")
	}
	if _, err := LobbyMask(make([]byte, OwnedSize-1)); err == nil {
		t.Error("LobbyMask short slice succeeded, want error")
	}
	if HasAnyLobby(make([]byte, OwnedSize-1)) {
		t.Error("HasAnyLobby short slice = true, want false")
	}

	// Non-lobby bits (bit 0 or bit 11) in +0x2020 must not count as owned lobbies.
	nonLobby := DefaultOwned()
	binary.BigEndian.PutUint32(nonLobby[LobbyMaskOffset:LobbyMaskOffset+4], (1<<0)|(1<<11))
	if HasAnyLobby(nonLobby) {
		t.Error("HasAnyLobby with bits 0 and 11 only = true, want false")
	}
	if m, err := LobbyMask(nonLobby); err != nil || m != 0 {
		t.Errorf("LobbyMask with bits 0 and 11 only = (%#x, %v), want (0, nil)", m, err)
	}
}

func setBits(base []byte, byteOff int, count int) []byte {
	out := append([]byte(nil), base...)
	for i := 0; i < count; i++ {
		bIdx := byteOff + i/8
		bit := uint8(i % 8)
		out[bIdx] |= 1 << bit
	}
	return out
}

func TestValidateBuy(t *testing.T) {
	base := DefaultOwned()

	t.Run("normal purchase +3 bits", func(t *testing.T) {
		next := setBits(base, 0x0100, 3)
		bal, err := ValidateBuy(base, next, 10_000, 5_000, false)
		if err != nil {
			t.Fatalf("ValidateBuy: %v", err)
		}
		if bal != 5_000 {
			t.Fatalf("balance = %d, want 5000", bal)
		}
	})

	t.Run("normal purchase 0 new bits (costume unlock outside owned bitset)", func(t *testing.T) {
		bal, err := ValidateBuy(base, DefaultOwned(), 10_000, 2_000, false)
		if err != nil {
			t.Fatalf("ValidateBuy 0 new bits: %v", err)
		}
		if bal != 8_000 {
			t.Fatalf("balance = %d, want 8000", bal)
		}
	})

	t.Run("32 newly set bits accepted", func(t *testing.T) {
		next := setBits(base, 0x0100, 32)
		bal, err := ValidateBuy(base, next, 10_000, 10_000, false)
		if err != nil {
			t.Fatalf("ValidateBuy 32 bits: %v", err)
		}
		if bal != 0 {
			t.Fatalf("balance = %d, want 0", bal)
		}
	})

	t.Run("33 newly set bits rejected", func(t *testing.T) {
		next := setBits(base, 0x0100, 33)
		if _, err := ValidateBuy(base, next, 10_000, 1_000, false); err == nil {
			t.Fatal("ValidateBuy 33 bits succeeded, want error")
		}
	})

	t.Run("insufficient balance rejected", func(t *testing.T) {
		next := setBits(base, 0x0100, 1)
		if _, err := ValidateBuy(base, next, 10_000, 10_001, false); err == nil {
			t.Fatal("ValidateBuy insufficient balance succeeded, want error")
		}
	})

	t.Run("cost=0 non-starter rejected", func(t *testing.T) {
		next := setBits(base, 0x0100, 1)
		if _, err := ValidateBuy(base, next, 10_000, 0, false); err == nil {
			t.Fatal("ValidateBuy cost=0 non-starter succeeded, want error")
		}
	})

	t.Run("cleared bit rejected", func(t *testing.T) {
		next := DefaultOwned()
		next[0x0000] &^= 0x04 // clear default avatar bit
		next[0x0100] |= 0x01
		if _, err := ValidateBuy(base, next, 10_000, 500, false); err == nil {
			t.Fatal("ValidateBuy cleared bit succeeded, want error")
		}
	})

	t.Run("wrong slice lengths rejected", func(t *testing.T) {
		if _, err := ValidateBuy(base[:OwnedSize-1], base, 10_000, 500, false); err == nil {
			t.Fatal("ValidateBuy short oldOwned succeeded, want error")
		}
		if _, err := ValidateBuy(base, base[:OwnedSize-1], 10_000, 500, false); err == nil {
			t.Fatal("ValidateBuy short newOwned succeeded, want error")
		}
	})

	t.Run("isFreeStarter rules", func(t *testing.T) {
		for _, id := range []uint8{1, 8, 10} {
			next, err := GrantLobbyBit(base, id)
			if err != nil {
				t.Fatalf("GrantLobbyBit(%d): %v", id, err)
			}
			bal, err := ValidateBuy(base, next, 10_000, 0, true)
			if err != nil {
				t.Fatalf("ValidateBuy starter lobby %d: %v", id, err)
			}
			if bal != 10_000 {
				t.Fatalf("starter balance = %d, want 10000", bal)
			}
		}

		// Rejected if caller already has a lobby.
		hasLobby, err := GrantLobbyBit(base, 1)
		if err != nil {
			t.Fatalf("GrantLobbyBit(1): %v", err)
		}
		hasTwoLobbies, err := GrantLobbyBit(hasLobby, 2)
		if err != nil {
			t.Fatalf("GrantLobbyBit(2): %v", err)
		}
		if _, err := ValidateBuy(hasLobby, hasTwoLobbies, 10_000, 0, true); err == nil {
			t.Fatal("starter accepted when oldOwned already had a lobby")
		}

		// Rejected if cost != 0.
		lobby1, _ := GrantLobbyBit(base, 1)
		if _, err := ValidateBuy(base, lobby1, 10_000, 1, true); err == nil {
			t.Fatal("starter accepted with non-zero cost")
		}

		// Rejected if 0 bits added.
		if _, err := ValidateBuy(base, DefaultOwned(), 10_000, 0, true); err == nil {
			t.Fatal("starter accepted with no bit added")
		}

		// Rejected if 2 lobby bits added.
		twoLobbies, _ := GrantLobbyBit(lobby1, 2)
		if _, err := ValidateBuy(base, twoLobbies, 10_000, 0, true); err == nil {
			t.Fatal("starter accepted with 2 lobby bits added")
		}

		// Rejected if 1 lobby bit + 1 non-lobby bit added.
		lobbyPlusExtra := setBits(lobby1, 0x0100, 1)
		if _, err := ValidateBuy(base, lobbyPlusExtra, 10_000, 0, true); err == nil {
			t.Fatal("starter accepted with extra non-lobby bit")
		}

		// Rejected if only non-lobby bit added (avatar bit or bit 0 / bit 11 in lobby mask).
		avatarOnly := setBits(base, 0x0100, 1)
		if _, err := ValidateBuy(base, avatarOnly, 10_000, 0, true); err == nil {
			t.Fatal("starter accepted with non-lobby bit")
		}
		bit0 := DefaultOwned()
		binary.BigEndian.PutUint32(bit0[LobbyMaskOffset:LobbyMaskOffset+4], 1<<0)
		if _, err := ValidateBuy(base, bit0, 10_000, 0, true); err == nil {
			t.Fatal("starter accepted with lobby bit 0")
		}
		bit11 := DefaultOwned()
		binary.BigEndian.PutUint32(bit11[LobbyMaskOffset:LobbyMaskOffset+4], 1<<11)
		if _, err := ValidateBuy(base, bit11, 10_000, 0, true); err == nil {
			t.Fatal("starter accepted with lobby bit 11")
		}
	})
}

func TestValidateMilestone(t *testing.T) {
	base := DefaultOwned()
	plusOne := setBits(base, 0x0200, 1)
	thresholds := []uint64{3600, 10800}

	t.Run("playtime below first threshold rejected", func(t *testing.T) {
		if _, err := ValidateMilestone(base, plusOne, 3599, 0, thresholds); err == nil {
			t.Fatal("ValidateMilestone(3599, 0) succeeded, want error")
		}
	})

	t.Run("first threshold claimed", func(t *testing.T) {
		nextMs, err := ValidateMilestone(base, plusOne, 4000, 0, thresholds)
		if err != nil {
			t.Fatalf("ValidateMilestone(4000, 0): %v", err)
		}
		if nextMs != 3600 {
			t.Fatalf("nextMilestone = %d, want 3600", nextMs)
		}
	})

	t.Run("exact boundary claims threshold", func(t *testing.T) {
		nextMs, err := ValidateMilestone(base, plusOne, 3600, 0, thresholds)
		if err != nil {
			t.Fatalf("ValidateMilestone(3600, 0): %v", err)
		}
		if nextMs != 3600 {
			t.Fatalf("nextMilestone = %d, want 3600", nextMs)
		}
	})

	t.Run("repeated claim rejected", func(t *testing.T) {
		if _, err := ValidateMilestone(base, plusOne, 4000, 3600, thresholds); err == nil {
			t.Fatal("ValidateMilestone(4000, 3600) succeeded, want error")
		}
	})

	t.Run("second threshold claimed", func(t *testing.T) {
		nextMs, err := ValidateMilestone(base, plusOne, 10800, 3600, thresholds)
		if err != nil {
			t.Fatalf("ValidateMilestone(10800, 3600): %v", err)
		}
		if nextMs != 10800 {
			t.Fatalf("nextMilestone = %d, want 10800", nextMs)
		}
	})

	t.Run("crossing multiple thresholds advances to highest crossed", func(t *testing.T) {
		nextMs, err := ValidateMilestone(base, plusOne, 12000, 0, []uint64{10800, 3600})
		if err != nil {
			t.Fatalf("ValidateMilestone(12000, 0): %v", err)
		}
		if nextMs != 10800 {
			t.Fatalf("nextMilestone = %d, want 10800", nextMs)
		}
	})

	t.Run("empty thresholds rejected", func(t *testing.T) {
		if _, err := ValidateMilestone(base, plusOne, 4000, 0, nil); err == nil {
			t.Fatal("ValidateMilestone(nil thresholds) succeeded, want error")
		}
		if _, err := ValidateMilestone(base, plusOne, 4000, 0, []uint64{}); err == nil {
			t.Fatal("ValidateMilestone(empty thresholds) succeeded, want error")
		}
	})

	t.Run("bitset rules enforced", func(t *testing.T) {
		cleared := DefaultOwned()
		cleared[0x0000] &^= 0x04
		if _, err := ValidateMilestone(base, cleared, 4000, 0, thresholds); err == nil {
			t.Fatal("ValidateMilestone accepted cleared bit")
		}
		if _, err := ValidateMilestone(base[:OwnedSize-1], plusOne, 4000, 0, thresholds); err == nil {
			t.Fatal("ValidateMilestone accepted short oldOwned")
		}
		if _, err := ValidateMilestone(base, plusOne[:OwnedSize-1], 4000, 0, thresholds); err == nil {
			t.Fatal("ValidateMilestone accepted short newOwned")
		}
		tooMany := setBits(base, 0x0200, 33)
		if _, err := ValidateMilestone(base, tooMany, 4000, 0, thresholds); err == nil {
			t.Fatal("ValidateMilestone accepted 33 new bits")
		}
		maxBits := setBits(base, 0x0200, 32)
		if nextMs, err := ValidateMilestone(base, maxBits, 4000, 0, thresholds); err != nil || nextMs != 3600 {
			t.Fatalf("ValidateMilestone 32 bits = (%d, %v), want (3600, nil)", nextMs, err)
		}
	})
}

func TestValidateAvatarPresent(t *testing.T) {
	if MaxAvatarPresentNewBits != 64 {
		t.Fatalf("MaxAvatarPresentNewBits = %d, want 64", MaxAvatarPresentNewBits)
	}
	base := DefaultOwned()

	t.Run("normal avatar type and variant bits pass", func(t *testing.T) {
		next := append([]byte(nil), base...)
		next[0x0002] |= 0x01 // non-human avatar type bit 8
		next[0x0050] |= 0x0F // 4 variant bits
		if err := ValidateAvatarPresent(base, next); err != nil {
			t.Fatalf("ValidateAvatarPresent normal avatar+variants: %v", err)
		}
	})

	t.Run("variant bits only pass", func(t *testing.T) {
		next := setBits(base, 0x0020, 64)
		if err := ValidateAvatarPresent(base, next); err != nil {
			t.Fatalf("ValidateAvatarPresent 64 variant bits: %v", err)
		}
	})

	t.Run("first human avatar bit 2..5 with starter clothing bits passes", func(t *testing.T) {
		for _, bit := range []uint8{2, 3, 4, 5} {
			next := append([]byte(nil), base...)
			next[0x0003] |= 1 << bit // BE u32 bits 2..5
			next[0x0060] |= 0x01     // variant bit
			next[0x1022] |= 0xFF     // starter human clothing bits (8 bits)
			next[0x1023] |= 0xFF     // starter human clothing bits (8 bits)
			if err := ValidateAvatarPresent(base, next); err != nil {
				t.Fatalf("ValidateAvatarPresent human bit %d + starter clothing: %v", bit, err)
			}
		}
	})

	t.Run("starter clothing bits without new human avatar bit rejected", func(t *testing.T) {
		// Non-human avatar bit set + starter clothing -> reject
		next := append([]byte(nil), base...)
		next[0x0002] |= 0x01
		next[0x1023] |= 0x01
		if err := ValidateAvatarPresent(base, next); err == nil {
			t.Fatal("ValidateAvatarPresent accepted starter clothing without human bit 2..5")
		}

		// Human avatar bit ALREADY owned in oldOwned -> starter clothing not newly unlocked -> reject
		alreadyHuman := append([]byte(nil), base...)
		alreadyHuman[0x0003] |= 1 << 2
		next2 := append([]byte(nil), alreadyHuman...)
		next2[0x0060] |= 0x01
		next2[0x1022] |= 0x01
		if err := ValidateAvatarPresent(alreadyHuman, next2); err == nil {
			t.Fatal("ValidateAvatarPresent accepted starter clothing when human bit was already owned")
		}
	})

	t.Run("non-starter item bits rejected even with human avatar bit", func(t *testing.T) {
		for _, off := range []int{0x1020, 0x1021, 0x1024, 0x1500, 0x201F} {
			next := append([]byte(nil), base...)
			next[0x0003] |= 1 << 2
			next[off] |= 0x01
			if err := ValidateAvatarPresent(base, next); err == nil {
				t.Fatalf("ValidateAvatarPresent accepted item byte %#04x", off)
			}
		}
	})

	t.Run("lobby bits and TV bytes rejected", func(t *testing.T) {
		lobbyNext, err := GrantLobbyBit(base, 8)
		if err != nil {
			t.Fatal(err)
		}
		lobbyNext[0x0050] |= 0x01
		if err := ValidateAvatarPresent(base, lobbyNext); err == nil {
			t.Fatal("ValidateAvatarPresent accepted lobby bit")
		}

		for _, off := range []int{0x2020, 0x203F, 0x2040, 0x2041, 0x2043} {
			next := append([]byte(nil), base...)
			next[0x0050] |= 0x01
			next[off] |= 0x02
			if err := ValidateAvatarPresent(base, next); err == nil {
				t.Fatalf("ValidateAvatarPresent accepted byte %#04x", off)
			}
		}
	})

	t.Run("cleared bit rejected", func(t *testing.T) {
		next := append([]byte(nil), base...)
		next[0x0000] &^= 0x04
		next[0x0050] |= 0x01
		if err := ValidateAvatarPresent(base, next); err == nil {
			t.Fatal("ValidateAvatarPresent accepted cleared bit")
		}
	})

	t.Run("identical owned rejected", func(t *testing.T) {
		if err := ValidateAvatarPresent(base, DefaultOwned()); err == nil {
			t.Fatal("ValidateAvatarPresent accepted identical owned")
		}
	})

	t.Run("over 64 newly set bits rejected", func(t *testing.T) {
		next := setBits(base, 0x0020, 65)
		if err := ValidateAvatarPresent(base, next); err == nil {
			t.Fatal("ValidateAvatarPresent accepted 65 new bits")
		}
	})

	t.Run("wrong slice lengths rejected", func(t *testing.T) {
		next := setBits(base, 0x0020, 1)
		if err := ValidateAvatarPresent(base[:OwnedSize-1], next); err == nil {
			t.Fatal("ValidateAvatarPresent accepted short oldOwned")
		}
		if err := ValidateAvatarPresent(base, next[:OwnedSize-1]); err == nil {
			t.Fatal("ValidateAvatarPresent accepted short newOwned")
		}
	})
}
