package main

import (
	"crypto/pbkdf2"
	"crypto/sha1"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
	"syscall"

	"golang.org/x/crypto/bcrypt"
)

// Private device data, outside the card and independent of app upgrades.
const settingsDir = "/usr/data/fiio/disctransfer"
const passwordFile = "sftp.bcrypt"

type store string

func (d store) verify(create bool) error {
	if create {
		if err := os.Mkdir(string(d), 0700); err != nil && !os.IsExist(err) {
			return err
		}
	}
	info, err := os.Lstat(string(d))
	if err != nil {
		return err
	}
	st := info.Sys().(*syscall.Stat_t)
	if !info.IsDir() || st.Uid != uint32(os.Geteuid()) || info.Mode().Perm()&0077 != 0 {
		return os.ErrPermission
	}
	var sd syscall.Stat_t
	if syscall.Stat(card, &sd) == nil && sd.Dev == st.Dev {
		return os.ErrPermission
	}
	return nil
}

func (d store) load(name string) ([]byte, error) {
	if err := d.verify(false); err != nil {
		return nil, err
	}
	f, err := os.OpenFile(filepath.Join(string(d), name), os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK, 0)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || !info.Mode().IsRegular() || !singleLink(info) || info.Mode().Perm()&0077 != 0 || info.Size() > 128 {
		return nil, os.ErrPermission
	}
	return io.ReadAll(io.LimitReader(f, 129))
}

func (d store) save(name string, data []byte) error {
	if err := d.verify(true); err != nil {
		return err
	}
	f, err := os.CreateTemp(string(d), ".new-")
	if err != nil {
		return err
	}
	defer os.Remove(f.Name())
	if _, err = f.Write(data); err == nil {
		err = f.Sync()
	}
	if e := f.Close(); err == nil {
		err = e
	}
	if err != nil {
		return err
	}
	return os.Rename(f.Name(), filepath.Join(string(d), name))
}

func (d store) remove(name string) error {
	err := d.verify(false)
	if err == nil {
		err = os.Remove(filepath.Join(string(d), name))
	}
	if errors.Is(err, os.ErrNotExist) {
		return nil
	}
	return err
}

func validSecret(b []byte, min, max int) bool {
	if len(b) < min || len(b) > max {
		return false
	}
	for _, v := range b {
		if v < 32 || v > 126 {
			return false
		}
	}
	return true
}

func (d store) customHash() ([]byte, error) {
	hash, err := d.load(passwordFile)
	if errors.Is(err, os.ErrNotExist) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	if cost, e := bcrypt.Cost(hash); e != nil || cost != bcrypt.DefaultCost || len(hash) != 60 {
		return nil, os.ErrInvalid
	}
	return hash, nil
}

// Local command mode. Secrets travel only over stdin or a private pipe.
// The saved Wi-Fi PSK is a reusable credential, even without the passphrase.
func (d store) command(args []string, in io.Reader, out io.Writer) error {
	read := func() ([]byte, error) { return io.ReadAll(io.LimitReader(in, 65)) }
	if len(args) == 1 {
		switch args[0] {
		case "--temporary":
			return d.remove(passwordFile)
		case "--password":
			b, err := read()
			if err != nil || !validSecret(b, 10, 64) {
				return os.ErrInvalid
			}
			hash, err := bcrypt.GenerateFromPassword(b, bcrypt.DefaultCost)
			clear(b)
			if err != nil {
				return err
			}
			return d.save(passwordFile, hash)
		}
	}
	if len(args) != 2 {
		return os.ErrInvalid
	}
	id := args[1]
	ssid, err := hex.DecodeString(id)
	if err != nil || len(ssid) == 0 || len(ssid) > 32 {
		return os.ErrInvalid
	}
	name := "wifi-" + strings.ToLower(id)
	switch args[0] {
	case "--forget":
		return d.remove(name)
	case "--recall":
		data, e := d.load(name)
		if e != nil {
			return e
		}
		key, e := hex.DecodeString(string(data))
		if e != nil || len(key) != 32 {
			return os.ErrInvalid
		}
		_, err = fmt.Fprintf(out, "%x", key)
		return err
	case "--derive", "--remember":
		b, e := read()
		if e != nil || !validSecret(b, 8, 64) {
			return os.ErrInvalid
		}
		defer clear(b)
		var key []byte
		if len(b) == 64 {
			key, e = hex.DecodeString(string(b))
		} else if args[0] == "--derive" {
			// WPA/WPA2 Personal prescribes PBKDF2-HMAC-SHA1, 4096 rounds.
			key, e = pbkdf2.Key(sha1.New, string(b), ssid, 4096, 32)
		}
		if e != nil || len(key) != 32 {
			return os.ErrInvalid
		}
		if args[0] == "--remember" {
			return d.save(name, []byte(hex.EncodeToString(key)))
		}
		_, err = fmt.Fprintf(out, "%x", key)
		return err
	}
	return os.ErrInvalid
}
