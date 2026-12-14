// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"archive/zip"
	"os"
	"path/filepath"
	"testing"
)

func TestQueueIPA(t *testing.T) {
	const job = "20261213-123456-789-01234567-1234-1234-1234-123456789abc"
	for _, extra := range []string{"metadata", "Payload/../bad", "Payload/Two.app/file", "Payload/One.app/Info.plist"} {
		t.Run(extra, func(test *testing.T) {
			root := test.TempDir()
			file, err := os.Create(filepath.Join(root, "Test.IPA"))
			if err != nil {
				test.Fatal(err)
			}
			archive := zip.NewWriter(file)
			for _, name := range []string{"Payload/One.app/Info.plist", extra} {
				entry, err := archive.Create(name)
				if err != nil {
					test.Fatal(err)
				}
				if _, err := entry.Write([]byte("test")); err != nil {
					test.Fatal(err)
				}
			}
			if archive.Close() != nil || file.Close() != nil {
				test.Fatal("cannot write test archive")
			}
			err = queueIPA([]string{root, job, file.Name()})
			valid := extra == "metadata"
			if (err == nil) != valid {
				test.Fatalf("unexpected result %v", err)
			}
			for _, path := range []string{ipaInbox + "/" + job, ipaJobs + "/" + job, ipaInbox + "/" + job + ".part"} {
				_, err := os.Stat(filepath.Join(root, path))
				if (err == nil) != (valid && filepath.Ext(path) != ".part") {
					test.Fatal(path, err)
				}
			}
		})
	}
}
