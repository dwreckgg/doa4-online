package app

import (
	"bytes"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
)

// shop_price_file: read at start, its path relative to the settings file; one
// log line says what is in use. A file that cannot be understood stops the
// start: a price list that is silently ignored would look like a working one.
func TestShopPriceFile(t *testing.T) {
	start := func(file, body string) (*Running, string, error) {
		t.Helper()
		p := writeSettings(t, `{"listen_tcp": "127.0.0.1:0", "listen_udp": "127.0.0.1:0", "shop_price_file": `+strconv.Quote(file)+`}`)
		dir := filepath.Dir(p)
		if _, err := Keygen(dir); err != nil {
			t.Fatal(err)
		}
		if body != "" {
			if err := os.WriteFile(filepath.Join(dir, file), []byte(body), 0o600); err != nil {
				t.Fatal(err)
			}
		}
		st, err := LoadSettings(p)
		if err != nil {
			t.Fatal(err)
		}
		var log bytes.Buffer
		r, err := Start(st, &log)
		if err == nil {
			r.Close()
		}
		var lines []string
		for _, l := range strings.Split(log.String(), "\n") {
			if _, rest, ok := strings.Cut(l, " shop prices: "); ok {
				lines = append(lines, rest)
			}
		}
		if err == nil && len(lines) != 1 {
			t.Fatalf("%d shop lines, want 1:\n%s", len(lines), log.String())
		}
		return r, strings.Join(lines, ""), err
	}

	r, line, err := start("prices.json", `{"100": 50, "101": 7}`) // made-up items
	if err != nil || r.st.ShopPrices()[100] != 50 || len(r.st.ShopPrices()) != 2 || line != "2 items from prices.json" {
		t.Fatalf("a price file: %v, line %q", err, line)
	}
	r, line, err = start("", "")
	if err != nil || r.st.ShopPrices() != nil || line != "no shop_price_file set, the game's own prices are taken" {
		t.Fatalf("no price file: %v, line %q", err, line)
	}
	r, line, err = start("prices.json", "")
	if err != nil || r.st.ShopPrices() != nil || line != "prices.json does not exist, the game's own prices are taken" {
		t.Fatalf("a missing price file: %v, line %q", err, line)
	}
	if _, _, err = start("prices.json", `{"100": "cheap"}`); err == nil || !strings.Contains(err.Error(), "shop_price_file") {
		t.Fatalf("a bad price file: %v, want an error naming the key", err)
	}
}
