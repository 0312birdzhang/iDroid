// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"syscall"
)

const ipaInbox = "private/var/mobile/Media/iDroidInbox"
const ipaJobs = "private/var/idroid/install-jobs"

func queueIPA(args []string) error {
	if len(args) != 3 || !regexp.MustCompile(`^\d{8}-\d{6}-\d{3}-[0-9a-f-]{36}$`).MatchString(args[1]) || !strings.EqualFold(filepath.Ext(args[2]), ".ipa") {
		return errors.New("expected ROOT JOB-ID FILE.ipa")
	}
	root, err := os.OpenRoot(args[0])
	if err != nil {
		return err
	}
	defer root.Close()
	archive, err := zip.OpenReader(args[2])
	if err != nil {
		return err
	}
	defer archive.Close()
	for _, dir := range []string{ipaInbox, ipaJobs} {
		if err := root.MkdirAll(dir, 0755); err != nil {
			return err
		}
	}
	entry := ipaInbox + "/" + args[1]
	stage := entry + ".part"
	if err := root.Mkdir(stage, 0700); err != nil {
		return err
	}
	defer root.RemoveAll(stage)
	dest, err := root.OpenRoot(stage)
	if err != nil {
		return err
	}
	defer dest.Close()
	var storage syscall.Statfs_t
	if err := syscall.Statfs(filepath.Join(args[0], stage), &storage); err != nil {
		return err
	}
	free := uint64(storage.Bavail) * uint64(storage.Bsize)
	var total uint64
	var app string
	for _, member := range archive.File {
		if !strings.HasPrefix(member.Name, "Payload/") || member.Name == "Payload/" {
			continue
		}
		name := strings.TrimSuffix(member.Name, "/")
		if !fs.ValidPath(name) || strings.Contains(name, `\`) || !(member.Mode().IsRegular() || member.Mode().IsDir()) {
			return errors.New("invalid IPA entry")
		}
		bundle, _, _ := strings.Cut(name[len("Payload/"):], "/")
		if !strings.HasSuffix(bundle, ".app") || (app != "" && app != bundle) {
			return errors.New("expected one .app in Payload")
		}
		app = bundle
		if free < 64<<20 || member.UncompressedSize64 > free-(64<<20) {
			return errors.New("insufficient space for IPA")
		}
		free -= member.UncompressedSize64
		total += member.UncompressedSize64
		if member.Mode().IsDir() {
			err = dest.MkdirAll(name, 0755)
		} else {
			err = extractIPAFile(dest, member)
		}
		if err != nil {
			return err
		}
	}
	if info, err := dest.Stat("Payload/" + app + "/Info.plist"); err != nil || !info.Mode().IsRegular() {
		return errors.New("missing app Info.plist")
	}
	job := ipaJobs + "/" + args[1]
	file, err := root.OpenFile(job, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0644)
	if err != nil {
		return err
	}
	name := strings.NewReplacer("\n", " ", "\r", " ").Replace(filepath.Base(args[2]))
	_, writeErr := fmt.Fprintf(file, "%s\n%d\nwaiting\n", name, total)
	if err := errors.Join(writeErr, file.Close()); err != nil {
		root.Remove(job)
		return err
	}
	if err := root.Rename(stage, entry); err != nil {
		root.Remove(job)
		return err
	}
	wake, err := root.OpenFile(ipaInbox+"/.wake", os.O_WRONLY|syscall.O_NONBLOCK|syscall.O_NOFOLLOW, 0)
	if err == nil {
		if info, err := wake.Stat(); err == nil && info.Mode()&os.ModeNamedPipe != 0 {
			syscall.Write(int(wake.Fd()), []byte{'\n'})
		}
		wake.Close()
	}
	return nil
}

func extractIPAFile(dest *os.Root, member *zip.File) error {
	if err := dest.MkdirAll(filepath.Dir(member.Name), 0755); err != nil {
		return err
	}
	input, err := member.Open()
	if err != nil {
		return err
	}
	defer input.Close()
	output, err := dest.OpenFile(member.Name, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0644|member.Mode().Perm()&0111)
	if err != nil {
		return err
	}
	_, copyErr := io.Copy(output, input)
	return errors.Join(copyErr, output.Close())
}
