package economy

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math/bits"
	"strconv"
)

// MaxItemId is the largest shop item id: one id for each bit of the owned area.
const MaxItemId = OwnedSize*8 - 1

// Prices is the shop's price list, item id to Zack Cash. An item id is the
// item's bit in the owned area (OwnedSize bytes of big-endian 32-bit words):
// 32 * word + bit, bit 0 being the word's lowest. A lobby's id is therefore
// 32 * (LobbyMaskOffset / 4) + its lobby id.
type Prices map[uint32]uint64

// ParsePrices reads a price file: one JSON object, "<item id>": <Zack Cash>.
func ParsePrices(b []byte) (Prices, error) {
	dec := json.NewDecoder(bytes.NewReader(b))
	var raw map[string]uint64
	if err := dec.Decode(&raw); err != nil {
		return nil, err
	}
	if _, err := dec.Token(); !errors.Is(err, io.EOF) {
		return nil, errors.New("more than one JSON value")
	}
	if len(raw) == 0 {
		return nil, errors.New("no item in it")
	}
	p := make(Prices, len(raw))
	for k, v := range raw {
		id, err := strconv.ParseUint(k, 10, 32)
		if err != nil || id > MaxItemId || strconv.FormatUint(id, 10) != k {
			return nil, fmt.Errorf("item id %q, must be a number from 0 to %d", k, MaxItemId)
		}
		if v > MaxZackCash {
			return nil, fmt.Errorf("item %s costs %d, must be at most %d", k, v, MaxZackCash)
		}
		p[uint32(id)] = v
	}
	return p, nil
}

// Check compares the cost of a purchase that took oldOwned to newOwned (both
// OwnedSize long) with the list. Only listed items can be judged: when every
// new item is listed the cost must be their sum, and with an unlisted one
// among them it must be at least the sum of the others. A purchase that adds
// no item passes.
func (p Prices) Check(oldOwned, newOwned []byte, cost uint64) error {
	var sum uint64
	items, listed := 0, 0
	for i := 0; i < OwnedSize; i += 4 {
		added := binary.BigEndian.Uint32(newOwned[i:]) &^ binary.BigEndian.Uint32(oldOwned[i:])
		for ; added != 0; added &= added - 1 {
			items++
			if v, ok := p[uint32(i*8+bits.TrailingZeros32(added))]; ok {
				listed++
				sum += v
			}
		}
	}
	if cost < sum || (items > 0 && listed == items && cost != sum) {
		return fmt.Errorf("economy: cost %d for %d items, the price list says %d", cost, items, sum)
	}
	return nil
}
