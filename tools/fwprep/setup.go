// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"flag"
	"fmt"
	"os"
	"os/signal"
	"path/filepath"
	"syscall"
)

// Progress records consumed by the Sailfish firmware setup UI.
func step(name string) { fmt.Println("step", name) }

// Same Apple CDN archive as Device.PHONE in the app. Keep the full IPSW so
// a second installation can read it in place with installFirmware.
const setupArchiveName = "iPhone14,7_27.2.1_24B156_Restore.ipsw"

var phoneArchive = archiveDownload{
	url:    "https://updates.cdn-apple.com/2026FallFCS/c88fcdd7-5c0b-4f57-81f3-42fc081327fc/" + setupArchiveName,
	size:   ipswSize,
	sha256: "ebff2c5b5f11cf3d77fae9e1e3d245548e46b741cfc39d121ba1f1e87f56f854",
}

// Device.PHONE.storageNeeded allows 50 GB including its selected members.
// Reserve the same room for preparation when using the complete IPSW.
const setupReserve = 39_200_000_000
const setupMarker = "harbour-guest-panel setup 1\n"

func setup(args []string) error {
	fl := flag.NewFlagSet("setup", flag.ExitOnError)
	directory := fl.String("directory", "", "directory for the IPSW and prepared system")
	ikernel := fl.String("ikernel", "", "path to ikernel")
	ipsw := fl.String("ipsw", "", "use an existing, verified IPSW in place")
	fl.Parse(args)
	if *directory == "" || *ikernel == "" || fl.NArg() != 0 {
		return fmt.Errorf("usage: fwprep setup -directory DIR -ikernel PATH [-ipsw FILE]")
	}
	dir, err := filepath.Abs(*directory)
	if err != nil {
		return err
	}
	kernel, err := filepath.Abs(*ikernel)
	if err != nil {
		return err
	}
	if info, err := os.Stat(kernel); err != nil || !info.Mode().IsRegular() || info.Mode().Perm()&0100 == 0 {
		return fmt.Errorf("ikernel is missing or not executable: %s", kernel)
	}
	if err := os.MkdirAll(dir, 0700); err != nil {
		return err
	}
	lock, err := os.OpenFile(filepath.Join(dir, ".setup.lock"), os.O_CREATE|os.O_RDWR|syscall.O_NOFOLLOW, 0600)
	if err != nil {
		return err
	}
	defer lock.Close()
	if err := syscall.Flock(int(lock.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
		return fmt.Errorf("cannot lock firmware setup: %w", err)
	}

	ready := filepath.Join(dir, "system")
	if _, err := os.Lstat(ready); err == nil {
		if preparedSystem(ready) {
			step("done")
			return nil
		}
		return fmt.Errorf("an incomplete system already exists at %s", ready)
	} else if !os.IsNotExist(err) {
		return err
	}
	step("checking")
	stage := filepath.Join(dir, ".setup")
	if err := openSetupStage(stage); err != nil {
		return err
	}
	if !preparedSystem(stage) {
		// The staging directory is reserved for this installer. An interrupted
		// extraction starts over and reuses the verified download.
		for _, name := range []string{"root", "disks"} {
			if err := os.RemoveAll(filepath.Join(stage, name)); err != nil {
				return err
			}
		}
		downloadPath := ""
		if *ipsw == "" {
			downloadPath = filepath.Join(dir, setupArchiveName)
		}
		if err := checkSetupSpace(dir, downloadPath); err != nil {
			return err
		}
		ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
		var file *os.File
		if *ipsw != "" {
			file, err = phoneArchive.openLocal(ctx, *ipsw)
		} else {
			file, err = phoneArchive.obtain(ctx, newDownloadClient(), downloadPath)
		}
		stop()
		if err != nil {
			return err
		}
		defer file.Close()
		if err := installFirmware(firmwares[phoneDevice], filepath.Join(stage, "firmware"),
			filepath.Join(stage, "root"), kernel, file, true); err != nil {
			return err
		}
	}
	if !preparedSystem(stage) {
		return fmt.Errorf("firmware preparation did not produce a bootable system")
	}
	if _, err := os.Lstat(ready); !os.IsNotExist(err) {
		return fmt.Errorf("cannot publish the prepared system at %s", ready)
	}
	if err := os.Rename(stage, ready); err != nil {
		return err
	}
	step("ready")
	return nil
}

func openSetupStage(dir string) error {
	marker := filepath.Join(dir, ".installer")
	if err := os.Mkdir(dir, 0700); err == nil {
		if err := os.WriteFile(marker, []byte(setupMarker), 0600); err != nil {
			os.Remove(dir)
			return err
		}
		return nil
	} else if !os.IsExist(err) {
		return err
	}
	info, err := os.Lstat(dir)
	if err != nil || !info.IsDir() {
		return fmt.Errorf("invalid setup directory: %s", dir)
	}
	if b, err := os.ReadFile(marker); err != nil || string(b) != setupMarker {
		return fmt.Errorf("setup directory is already in use: %s", dir)
	}
	return nil
}

func preparedSystem(dir string) bool {
	for _, name := range []string{"root/sbin/launchd", "root/.system-volume", "root/private/var/.data-volume", "disks/disk0s1"} {
		info, err := os.Stat(filepath.Join(dir, name))
		if err != nil || !info.Mode().IsRegular() {
			return false
		}
	}
	return true
}

func checkSetupSpace(dir, downloadPath string) error {
	var remaining int64
	if downloadPath != "" {
		remaining = phoneArchive.size
		for _, path := range []string{downloadPath, downloadPath + ".part"} {
			if info, err := os.Lstat(path); err == nil && info.Mode().IsRegular() && info.Size() <= phoneArchive.size {
				remaining -= info.Size()
				break
			}
		}
	}
	var storage syscall.Statfs_t
	if err := syscall.Statfs(dir, &storage); err != nil {
		return err
	}
	free := int64(storage.Bavail) * int64(storage.Bsize)
	if needed := remaining + setupReserve; free < needed {
		return fmt.Errorf("Need %.1f GB free for setup (%.1f GB available).", float64(needed)/1e9, float64(free)/1e9)
	}
	return nil
}
