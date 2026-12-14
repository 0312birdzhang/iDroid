// SPDX-License-Identifier: GPL-3.0-or-later
package main

import (
	"os"
	"path/filepath"
	"testing"
)

func TestSetupProfiles(t *testing.T) {
	for _, model := range []string{phoneDevice, "iPad14,1"} {
		p, err := profileForSetup(model)
		if err != nil {
			t.Fatal(err)
		}
		if p.archive.size != firmwares[model].ipswSize || len(p.archive.sha256) != 64 || p.reserve < 39_000_000_000 {
			t.Fatalf("invalid profile for %s: %+v", model, p)
		}
	}
	for _, model := range []string{"", macDevice, "Watch7,2", "unknown"} {
		if _, err := profileForSetup(model); err == nil {
			t.Fatalf("accepted %q", model)
		}
	}
}

func TestWatchSetup(t *testing.T) {
	const model = "Watch7,1"
	p, err := profileForSetup(model)
	if err != nil || p.archiveName != "Watch7,1_27.2_24S118_Restore.ipsw" ||
		filepath.Base(p.archive.url) != p.archiveName || p.archive.size != 5578255034 ||
		len(p.archive.sha256) != 64 || p.reserve != 19_000_000_000 {
		t.Fatalf("invalid watch profile: %+v, %v", p, err)
	}
	if members := firmwares[model].members(); len(members) != 2 || members[1].name != "141-08453-168.dmg.aea" {
		t.Fatalf("expected the watch tree and System image only: %+v", members)
	}
	dir := filepath.Join(t.TempDir(), ".setup")
	if err := openSetupStageForDevice(dir, model); err != nil {
		t.Fatal(err)
	}
	if err := checkSetupDevice(dir, model); err != nil {
		t.Fatal(err)
	}
	for _, other := range []string{phoneDevice, "iPad14,1"} {
		if openSetupStageForDevice(dir, other) == nil || checkSetupDevice(dir, other) == nil {
			t.Fatalf("%s reused watch files", other)
		}
	}
}

func TestSetupDeviceIsolation(t *testing.T) {
	dir := filepath.Join(t.TempDir(), ".setup")
	if err := openSetupStageForDevice(dir, "iPad14,1"); err != nil {
		t.Fatal(err)
	}
	if err := openSetupStageForDevice(dir, "iPad14,1"); err != nil {
		t.Fatal(err)
	}
	if err := openSetupStageForDevice(dir, phoneDevice); err == nil {
		t.Fatal("phone reused iPad stage")
	}
	if err := checkSetupDevice(dir, phoneDevice); err == nil {
		t.Fatal("phone accepted iPad system")
	}
	if err := checkSetupDevice(dir, "iPad14,1"); err != nil {
		t.Fatal(err)
	}
	legacy := filepath.Join(t.TempDir(), ".setup")
	if err := openSetupStage(legacy); err != nil {
		t.Fatal(err)
	}
	if err := os.Mkdir(filepath.Join(legacy, "root"), 0700); err != nil {
		t.Fatal(err)
	}
	if err := openSetupStageForDevice(legacy, "iPad14,1"); err == nil {
		t.Fatal("iPad reused legacy phone stage")
	}
	if err := openSetupStageForDevice(legacy, phoneDevice); err != nil {
		t.Fatal(err)
	}
}
