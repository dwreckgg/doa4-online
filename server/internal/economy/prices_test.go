package economy

import (
	"strings"
	"testing"
)

// Item ids and prices here are made up.

func withItems(t *testing.T, ids ...uint32) []byte {
	t.Helper()
	b := DefaultOwned()
	for _, id := range ids {
		b[id/32*4+3-id%32/8] |= 1 << (id % 8)
	}
	return b
}

func TestItemIdOfALobby(t *testing.T) {
	want, err := GrantLobbyBit(DefaultOwned(), 3)
	if err != nil {
		t.Fatal(err)
	}
	p := Prices{32*(LobbyMaskOffset/4) + 3: 70}
	if p.Check(DefaultOwned(), want, 70) != nil || p.Check(DefaultOwned(), want, 69) == nil {
		t.Fatal("the id 32 * (LobbyMaskOffset / 4) + 3 is not lobby 3")
	}
}

func TestPricesCheck(t *testing.T) {
	p := Prices{100: 50, 101: 7, 4000: 0}
	owned := withItems(t, 100)
	for _, c := range []struct {
		name string
		old  []byte
		new  []byte
		cost uint64
		ok   bool
	}{
		{"the price", DefaultOwned(), withItems(t, 100), 50, true},
		{"cheaper", DefaultOwned(), withItems(t, 100), 49, false},
		{"dearer", DefaultOwned(), withItems(t, 100), 51, false},
		{"two items", DefaultOwned(), withItems(t, 100, 101), 57, true},
		{"two items for one price", DefaultOwned(), withItems(t, 100, 101), 50, false},
		{"what is owned already is not paid again", owned, withItems(t, 100, 101), 7, true},
		{"an item listed as a free extra", DefaultOwned(), withItems(t, 101, 4000), 7, true},
		{"an unlisted item at any price", DefaultOwned(), withItems(t, 200), 1, true},
		{"an unlisted item does not hide a listed one", DefaultOwned(), withItems(t, 100, 200), 49, false},
		{"a listed and an unlisted one", DefaultOwned(), withItems(t, 100, 200), 60, true},
		{"no new item (a costume detail)", owned, owned, 3, true},
	} {
		if err := p.Check(c.old, c.new, c.cost); (err == nil) != c.ok {
			t.Errorf("%s: %v, want ok = %v", c.name, err, c.ok)
		}
	}
	if err := Prices(nil).Check(DefaultOwned(), withItems(t, 100), 1); err != nil {
		t.Errorf("no list: %v", err)
	}
}

func TestParsePrices(t *testing.T) {
	p, err := ParsePrices([]byte(` {"100": 50, "0": 0, "66079": 999999999} `))
	if err != nil || len(p) != 3 || p[100] != 50 || p[66079] != 999_999_999 {
		t.Fatalf("ParsePrices = (%v, %v)", p, err)
	}
	for body, needle := range map[string]string{
		``:                        "EOF",
		`{}`:                      "no item",
		`null`:                    "no item",
		`{"100": 50} {"101": 50}`: "more than one",
		`{"100": 50}]`:            "",
		`{"66080": 1}`:            "66080",
		`{"-1": 1}`:               "-1",
		`{"0100": 1}`:             "0100",
		`{"lobby": 1}`:            "lobby",
		`{"100": -5}`:             "",
		`{"100": 1.5}`:            "",
		`{"100": "50"}`:           "",
		`{"100": 1000000000}`:     "1000000000",
	} {
		if p, err := ParsePrices([]byte(body)); err == nil || !strings.Contains(err.Error(), needle) {
			t.Errorf("%s: (%v, %v), want an error naming %q", body, p, err, needle)
		}
	}
}
