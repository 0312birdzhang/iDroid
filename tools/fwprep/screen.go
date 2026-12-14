// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"crypto/sha256"
	"fmt"
	"os"
	"path/filepath"
)

// UUID and subcache layout measured on the prepared iPhone14,7 24B156 cache.
// Publish the adapter before its caller. A retry after interruption can finish
// the second rename without losing the original hard-linked files.
func updateScreenCache(dir string) error {
	base := filepath.Join(dir, "dyld_shared_cache_arm64e")
	f, err := os.Open(base)
	if err != nil {
		return err
	}
	var id [16]byte
	_, err = f.ReadAt(id[:], 0x58)
	f.Close()
	if err != nil || fmt.Sprintf("%x", id) != "2031cc2ca338374fac86d04d7e4b2b5c" {
		return fmt.Errorf("unsupported screen cache, expected iPhone14,7 24B156")
	}
	var patches []codePatch
	for _, p := range codePatches {
		if _, ok := screenPatchDigests[p.addr]; ok {
			patches = append(patches, p)
		}
	}
	type change struct {
		path string
		data []byte
		mode os.FileMode
	}
	var pending []change
	for _, suffix := range []string{".06", ".05"} {
		path := base + suffix
		info, err := os.Lstat(path)
		if err != nil {
			return err
		}
		if !info.Mode().IsRegular() || info.Size() > 160<<20 {
			return fmt.Errorf("unexpected screen subcache %s", path)
		}
		data, err := os.ReadFile(path)
		if err != nil {
			return err
		}
		var part []codePatch
		for _, p := range patches {
			if (p.addr == screenAdapterAddress) == (suffix == ".06") {
				part = append(part, p)
			}
		}
		original := sha256.Sum256(data)
		count, err := applyPatches(data, part)
		if err != nil {
			return err
		}
		if count != len(part) || count == 0 {
			return fmt.Errorf("incomplete screen mapping in %s", path)
		}
		if original != sha256.Sum256(data) {
			pending = append(pending, change{path, data, info.Mode().Perm()})
		}
	}
	for _, c := range pending {
		backup := c.path + ".before-screen-v6"
		if err := os.Link(c.path, backup); err != nil {
			old, e1 := os.Lstat(backup)
			current, e2 := os.Lstat(c.path)
			if e1 != nil || e2 != nil || !os.SameFile(old, current) {
				return err
			}
		}
	}
	for _, c := range pending {
		if err := writeFileAtomicMode(c.path, c.data, c.mode); err != nil {
			return err
		}
	}
	return writeFileAtomic(filepath.Join(dir, "idroid-screen-v6"), []byte("6\n"))
}
