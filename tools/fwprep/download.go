// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"io"
	"net/http"
	"os"
	"syscall"
	"time"
)

type archiveDownload struct {
	url    string
	size   int64
	sha256 string
}

const downloadIdleTimeout = 45 * time.Second

func newDownloadClient() *http.Client {
	transport := http.DefaultTransport.(*http.Transport).Clone()
	transport.ResponseHeaderTimeout = downloadIdleTimeout
	transport.DisableCompression = true
	return &http.Client{
		Transport: transport,
		CheckRedirect: func(req *http.Request, via []*http.Request) error {
			if len(via) >= 10 || req.URL.Scheme != "https" {
				return fmt.Errorf("invalid firmware download redirect")
			}
			return nil
		},
	}
}

func (a archiveDownload) openLocal(ctx context.Context, path string) (*os.File, error) {
	file, err := os.OpenFile(path, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK, 0)
	if err != nil {
		return nil, err
	}
	if err := a.verify(ctx, file); err != nil {
		file.Close()
		return nil, fmt.Errorf("local IPSW: %w", err)
	}
	return file, nil
}

// obtain returns the verified archive open for installFirmware. A completed file
// placed by the user is used in place and never replaced or removed.
func (a archiveDownload) obtain(ctx context.Context, client *http.Client, path string) (*os.File, error) {
	file, err := a.openLocal(ctx, path)
	if err == nil || !os.IsNotExist(err) {
		return file, err
	}

	partial := path + ".part"
	file, err = os.OpenFile(partial, os.O_CREATE|os.O_RDWR|syscall.O_NOFOLLOW|syscall.O_NONBLOCK, 0600)
	if err != nil {
		return nil, err
	}
	if err := a.finish(ctx, client, file, partial, path); err != nil {
		file.Close()
		return nil, err
	}
	return file, nil
}

func (a archiveDownload) finish(ctx context.Context, client *http.Client, file *os.File, partial, path string) error {
	info, err := file.Stat()
	if err != nil {
		return err
	}
	if !info.Mode().IsRegular() || info.Size() > a.size {
		return fmt.Errorf("invalid partial IPSW: %s", partial)
	}
	if info.Size() < a.size {
		if err := a.fetch(ctx, client, file, info.Size()); err != nil {
			return err
		}
	}
	if err := a.verify(ctx, file); err != nil {
		// Keep interrupted work. Only discard a complete, corrupt transfer so
		// the next attempt can start cleanly.
		if err == errArchiveChecksum {
			if removeErr := os.Remove(partial); removeErr != nil {
				return fmt.Errorf("%w; could not remove the partial file: %v", err, removeErr)
			}
		}
		return err
	}
	if err := file.Sync(); err != nil {
		return err
	}
	// Link publishes atomically without replacing a file that appeared while
	// the download was running. Both names are in the same user directory.
	if err := os.Link(partial, path); err != nil {
		return err
	}
	return os.Remove(partial)
}

func (a archiveDownload) fetch(ctx context.Context, client *http.Client, file *os.File, offset int64) error {
	if _, err := file.Seek(offset, io.SeekStart); err != nil {
		return err
	}
	step("download")
	fmt.Printf("progress %d %d\n", offset, a.size)
	ctx, cancel := context.WithCancel(ctx)
	defer cancel()
	watchdog := time.AfterFunc(downloadIdleTimeout, cancel)
	defer watchdog.Stop()

	req, err := http.NewRequestWithContext(ctx, http.MethodGet, a.url, nil)
	if err != nil {
		return err
	}
	req.Header.Set("Range", fmt.Sprintf("bytes=%d-%d", offset, a.size-1))
	req.Header.Set("Accept-Encoding", "identity")
	resp, err := client.Do(req)
	if err != nil {
		return fmt.Errorf("firmware download: %w", err)
	}
	defer resp.Body.Close()
	switch resp.StatusCode {
	case http.StatusPartialContent:
		expected := fmt.Sprintf("bytes %d-%d/%d", offset, a.size-1, a.size)
		if resp.Header.Get("Content-Range") != expected {
			return fmt.Errorf("unexpected firmware Content-Range: %q", resp.Header.Get("Content-Range"))
		}
	case http.StatusOK:
		if offset != 0 {
			return fmt.Errorf("the server did not honor the resume request")
		}
	default:
		return fmt.Errorf("firmware download: HTTP %s", resp.Status)
	}
	remaining := a.size - offset
	if resp.Uncompressed || (resp.ContentLength >= 0 && resp.ContentLength != remaining) {
		return fmt.Errorf("unexpected firmware response length or encoding")
	}
	progress := &downloadProgress{ctx: ctx, dst: file, done: offset, total: a.size, watchdog: watchdog}
	if _, err := io.CopyN(progress, resp.Body, remaining); err != nil {
		return fmt.Errorf("firmware download interrupted at %d bytes: %w", progress.done, err)
	}
	return nil
}

var errArchiveChecksum = fmt.Errorf("IPSW SHA-256 does not match the selected firmware")

func (a archiveDownload) verify(ctx context.Context, file *os.File) error {
	info, err := file.Stat()
	if err != nil {
		return err
	}
	if !info.Mode().IsRegular() || info.Size() != a.size {
		return fmt.Errorf("unexpected IPSW size (%d bytes, expected %d)", info.Size(), a.size)
	}
	if _, err := file.Seek(0, io.SeekStart); err != nil {
		return err
	}
	step("verify")
	h := sha256.New()
	progress := &downloadProgress{ctx: ctx, dst: h, total: a.size}
	if _, err := io.Copy(progress, io.LimitReader(file, a.size)); err != nil {
		return err
	}
	if hex.EncodeToString(h.Sum(nil)) != a.sha256 {
		return errArchiveChecksum
	}
	return nil
}

type downloadProgress struct {
	ctx      context.Context
	dst      io.Writer
	done     int64
	total    int64
	last     time.Time
	watchdog *time.Timer
}

func (p *downloadProgress) Write(data []byte) (int, error) {
	if err := p.ctx.Err(); err != nil {
		return 0, err
	}
	if p.watchdog != nil {
		p.watchdog.Reset(downloadIdleTimeout)
	}
	n, err := p.dst.Write(data)
	p.done += int64(n)
	now := time.Now()
	if now.Sub(p.last) >= time.Second || p.done == p.total {
		fmt.Printf("progress %d %d\n", p.done, p.total)
		p.last = now
	}
	return n, err
}
