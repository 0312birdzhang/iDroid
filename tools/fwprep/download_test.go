// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"crypto/sha256"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"
)

func TestFreshArchive(t *testing.T) {
	const original = "fresh firmware"
	s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if got := r.Header.Get("Range"); got != "bytes=0-13" {
			t.Errorf("Range = %q", got)
		}
		fmt.Fprint(w, original)
	}))
	defer s.Close()
	a := archiveDownload{s.URL, int64(len(original)), fmt.Sprintf("%x", sha256.Sum256([]byte(original)))}
	path := filepath.Join(t.TempDir(), "test.ipsw")
	file, err := a.obtain(context.Background(), s.Client(), path)
	if err != nil {
		t.Fatal(err)
	}
	file.Close()
	if b, err := os.ReadFile(path); err != nil || string(b) != original {
		t.Fatalf("completed archive = %q, %v", b, err)
	}
}

func TestResumeArchive(t *testing.T) {
	const original = "fixture firmware"
	for _, correctRange := range []bool{true, false} {
		t.Run(fmt.Sprintf("valid_range_%t", correctRange), func(t *testing.T) {
			s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
				if got := r.Header.Get("Range"); got != "bytes=7-15" {
					t.Errorf("Range = %q", got)
					w.WriteHeader(http.StatusBadRequest)
					return
				}
				rangeHeader := "bytes 0-8/16"
				if correctRange {
					rangeHeader = "bytes 7-15/16"
				}
				w.Header().Set("Content-Range", rangeHeader)
				w.WriteHeader(http.StatusPartialContent)
				fmt.Fprint(w, original[7:])
			}))
			defer s.Close()
			a := archiveDownload{s.URL, int64(len(original)), fmt.Sprintf("%x", sha256.Sum256([]byte(original)))}
			path := filepath.Join(t.TempDir(), "test.ipsw")
			if err := os.WriteFile(path+".part", []byte(original[:7]), 0600); err != nil {
				t.Fatal(err)
			}
			file, err := a.obtain(context.Background(), s.Client(), path)
			if correctRange {
				if err != nil {
					t.Fatal(err)
				}
				file.Close()
				if out, err := os.ReadFile(path); err != nil || string(out) != original {
					t.Fatalf("completed archive = %q, %v", out, err)
				}
				if _, err := os.Stat(path + ".part"); !os.IsNotExist(err) {
					t.Fatalf("partial remains: %v", err)
				}
			} else {
				if err == nil {
					file.Close()
					t.Fatal("invalid Content-Range was accepted")
				}
				if out, err := os.ReadFile(path + ".part"); err != nil || string(out) != original[:7] {
					t.Fatalf("partial changed: %q, %v", out, err)
				}
			}
		})
	}
}

func TestInvalidLocalArchiveIsPreserved(t *testing.T) {
	path := filepath.Join(t.TempDir(), "test.ipsw")
	if err := os.WriteFile(path, []byte("bad"), 0600); err != nil {
		t.Fatal(err)
	}
	a := archiveDownload{size: 3, sha256: fmt.Sprintf("%x", sha256.Sum256([]byte("yes")))}
	if file, err := a.obtain(context.Background(), nil, path); err == nil {
		file.Close()
		t.Fatal("invalid local IPSW was accepted")
	}
	if b, err := os.ReadFile(path); err != nil || string(b) != "bad" {
		t.Fatalf("local IPSW changed: %q, %v", b, err)
	}
}

func TestOpenLocalArchiveInPlace(t *testing.T) {
	const content = "downloaded IPSW fixture"
	path := filepath.Join(t.TempDir(), "My iPhone restore.ipsw")
	if err := os.WriteFile(path, []byte(content), 0400); err != nil {
		t.Fatal(err)
	}
	before, err := os.Stat(path)
	if err != nil {
		t.Fatal(err)
	}
	a := archiveDownload{size: int64(len(content)), sha256: fmt.Sprintf("%x", sha256.Sum256([]byte(content)))}
	f, err := a.openLocal(context.Background(), path)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	opened, err := f.Stat()
	if err != nil || !os.SameFile(before, opened) {
		t.Fatalf("import did not open the original IPSW: %v", err)
	}
}
