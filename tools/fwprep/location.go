// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/binary"
	"fmt"
	"os"
	"path/filepath"
	"strings"
)

func locationCmd(args []string) error {
	if len(args) != 2 {
		return fmt.Errorf("location needs ROOT PROVIDER")
	}
	root, err := filepath.EvalSymlinks(args[0])
	if err != nil {
		return err
	}
	dir, err := filepath.EvalSymlinks(filepath.Join(root, "usr/libexec"))
	if err != nil {
		return err
	}
	relative, err := filepath.Rel(root, dir)
	if err != nil || relative == ".." || strings.HasPrefix(relative, ".."+string(filepath.Separator)) {
		return fmt.Errorf("guest usr/libexec is outside the firmware root")
	}
	module, err := os.ReadFile(args[1])
	if err != nil {
		return err
	}
	word := binary.LittleEndian.Uint32
	if len(module) < 32 || word(module) != 0xfeedfacf || word(module[4:]) != 0x0100000c ||
		word(module[8:]) != 0x80000002 || word(module[12:]) != 6 {
		return fmt.Errorf("location provider is not an arm64e iOS dylib")
	}
	return writeFileIfChanged(filepath.Join(dir, "idroid-gps.dylib"), module)
}
