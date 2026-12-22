package main

import (
	"bytes"
	"fmt"
	"io"
	"net"
	"os"

	"path/filepath"

	"testing"
	"time"

	"github.com/pkg/sftp"
	"golang.org/x/crypto/ssh"
)

type fixture struct {
	*service
	addr string
	dir  string
	stop io.Closer
	done chan error
}

func start(t *testing.T) *fixture { return startWithHash(t, nil) }
func startWithHash(t *testing.T, hash []byte) *fixture {
	t.Helper()
	dir := t.TempDir()
	root, err := os.OpenRoot(dir)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { root.Close() })
	srv, err := configuredService(&share{root: root}, hash)
	if err != nil {
		t.Fatal(err)
	}
	ln, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	pr, pw := io.Pipe()
	f := &fixture{srv, ln.Addr().String(), dir, pw, make(chan error, 1)}
	go func() { f.done <- srv.run(ln, pr, io.Discard); close(f.done) }()
	t.Cleanup(func() {
		f.stop.Close()
		select {
		case e := <-f.done:
			if e != nil {
				t.Error(e)
			}
		case <-time.After(4 * time.Second):
			t.Error("shutdown timeout")
		}
	})
	return f
}
func (f *fixture) dial(pass string) (*ssh.Client, error) {
	return ssh.Dial("tcp", f.addr, &ssh.ClientConfig{User: user, Timeout: 4 * time.Second,
		Auth: []ssh.AuthMethod{ssh.Password(pass)}, HostKeyCallback: func(_ string, _ net.Addr, k ssh.PublicKey) error {
			if ssh.FingerprintSHA256(k) != f.fingerprint {
				return fmt.Errorf("wrong fingerprint")
			}
			return nil
		}})
}
func TestTransfer(t *testing.T) {
	f := start(t)
	c, e := f.dial(f.password)
	if e != nil {
		t.Fatal(e)
	}
	defer c.Close()
	sc, e := sftp.NewClient(c)
	if e != nil {
		t.Fatal(e)
	}
	defer sc.Close()
	if wd, e := sc.Getwd(); e != nil || wd != "/" {
		t.Fatal(wd, e)
	}
	if e = sc.Mkdir("/演示"); e != nil {
		t.Fatal(e)
	}
	in := bytes.Repeat([]byte("DiscTransfer\x00\xff"), 90000)
	h, e := sc.Create("/演示/new.part")
	if e != nil {
		t.Fatal(e)
	}
	if _, e = h.Write(in); e != nil {
		t.Fatal(e)
	}
	if e = h.Close(); e != nil {
		t.Fatal(e)
	}
	if e = sc.PosixRename("/演示/new.part", "/演示/01.flac"); e != nil {
		t.Fatal(e)
	}
	l, e := sc.ReadDir("/演示")
	if e != nil || len(l) != 1 || l[0].Name() != "01.flac" {
		t.Fatal(l, e)
	}
	h, e = sc.Open("/演示/01.flac")
	if e != nil {
		t.Fatal(e)
	}
	out, e := io.ReadAll(h)
	h.Close()
	if e != nil || !bytes.Equal(in, out) {
		t.Fatal("content mismatch", e)
	}
	if e = sc.Remove("/演示/01.flac"); e != nil {
		t.Fatal(e)
	}
	if e = sc.RemoveDirectory("/演示"); e != nil {
		t.Fatal(e)
	}
	if f.clients.Load() != 1 {
		t.Fatal("session count")
	}
	f.stop.Close()
	select {
	case e = <-f.done:
		if e != nil {
			t.Fatal(e)
		}
	case <-time.After(3 * time.Second):
		t.Fatal("stop failed")
	}
	if _, e = sc.Stat("/"); e == nil {
		t.Fatal("session survived stop")
	}
}
func TestRestrictions(t *testing.T) {
	f := start(t)
	if c, e := f.dial("wrong"); e == nil {
		c.Close()
		t.Fatal("accepted bad password")
	}
	c, e := f.dial(f.password)
	if e != nil {
		t.Fatal(e)
	}
	defer c.Close()
	if _, _, e := c.OpenChannel("direct-tcpip", nil); e == nil {
		t.Fatal("forwarding accepted")
	}
	if ok, _, _ := c.SendRequest("tcpip-forward", true, nil); ok {
		t.Fatal("remote forwarding accepted")
	}
	session, e := c.NewSession()
	if e != nil {
		t.Fatal(e)
	}
	defer session.Close()
	if session.Shell() == nil || session.Start("true") == nil || session.RequestSubsystem("other") == nil {
		t.Fatal("accepted non-SFTP request")
	}
	c2, e := f.dial(f.password)
	if e != nil {
		t.Fatal(e)
	}
	defer c2.Close()
	sc, e := sftp.NewClient(c2)
	if e != nil {
		t.Fatal(e)
	}
	defer sc.Close()
	if sc.Symlink("/etc", "/alias") == nil || sc.Link("a", "b") == nil || sc.RemoveDirectory("/") == nil {
		t.Fatal("accepted forbidden operation")
	}
	secret := filepath.Join(filepath.Dir(f.dir), "outside")
	if e = os.WriteFile(secret, []byte("private"), 0600); e != nil {
		t.Fatal(e)
	}
	for _, name := range []string{"../outside", "/../../outside", "/etc/passwd", "/../apps/disctransfer/app.json", "C:\\Windows", "/..\\outside"} {
		if _, e = sc.Open(name); e == nil {
			t.Fatal("escaped root", name)
		}
	}
	if e = os.Symlink(filepath.Dir(f.dir), filepath.Join(f.dir, "escape")); e == nil {
		if _, e = sc.Create("/escape/outside"); e == nil {
			t.Fatal("write through symlink")
		}
	}
	b, e := os.ReadFile(secret)
	if e != nil || string(b) != "private" {
		t.Fatal("outside file modified")
	}
}
func TestLargeFolderAndSessions(t *testing.T) {
	f := start(t)
	for n := 0; n < 251; n++ {
		if err := os.WriteFile(filepath.Join(f.dir, fmt.Sprintf("%03d.flac", n)), []byte{0, 1, 2}, 0644); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.Link(filepath.Join(f.dir, "000.flac"), filepath.Join(f.dir, "alias")); err != nil {
		t.Fatal(err)
	}
	for i := 0; i < 3; i++ {
		c, err := f.dial(f.password)
		if err != nil {
			t.Fatal(err)
		}
		defer c.Close()
		sc, err := sftp.NewClient(c)
		if err != nil {
			t.Fatal(err)
		}
		defer sc.Close()
		list, err := sc.ReadDir("/")
		if err != nil || len(list) != 250 {
			t.Fatal("listing", len(list), err)
		}
		if _, err = sc.Open("alias"); err == nil {
			t.Fatal("opened a hard link")
		}
		if err = sc.Chmod("/001.flac", 0777); err == nil {
			t.Fatal("chmod permitted")
		}
	}
	if c, err := f.dial(f.password); err == nil {
		c.Close()
		t.Fatal("exceeded session limit")
	}
}

func TestRotate(t *testing.T) {
	a := start(t)
	b := start(t)
	if a.password == b.password || a.fingerprint == b.fingerprint {
		t.Fatal("reused credentials")
	}
	if c, err := b.dial(a.password); err == nil {
		c.Close()
		t.Fatal("accepted old password")
	}
}

func TestCardPolicy(t *testing.T) {
	f := start(t)
	for _, dir := range []string{"apps", "System Volume Information", "$RECYCLE.BIN", "LOST.DIR", "aPpS", "apps. "} {
		if err := os.Mkdir(filepath.Join(f.dir, dir), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(filepath.Join(f.dir, dir, "sample"), []byte("read only"), 0644); err != nil {
			t.Fatal(err)
		}
	}
	c, err := f.dial(f.password)
	if err != nil {
		t.Fatal(err)
	}
	defer c.Close()
	sc, err := sftp.NewClient(c)
	if err != nil {
		t.Fatal(err)
	}
	defer sc.Close()
	if err = sc.Mkdir("/Podcasts"); err != nil {
		t.Fatal(err)
	}
	h, err := sc.Create("/Podcasts/new")
	if err != nil {
		t.Fatal(err)
	}
	if _, err = h.Write([]byte("ok")); err != nil {
		t.Fatal(err)
	}
	h.Close()
	for _, name := range []string{"/apps", "/System Volume Information", "/$RECYCLE.BIN", "/LOST.DIR", "/aPpS", "/apps. "} {
		file := name + "/sample"
		h, e := sc.Open(file)
		if e != nil {
			t.Fatal(e)
		}
		b, e := io.ReadAll(h)
		h.Close()
		if e != nil || string(b) != "read only" {
			t.Fatal("bad protected read", name, e)
		}
		if _, e = sc.Create(file); e == nil {
			t.Fatal("allowed truncation", name)
		}
		if sc.Truncate(file, 0) == nil || sc.Remove(file) == nil || sc.Mkdir(name+"/dir") == nil ||
			sc.Rename(file, "/move") == nil || sc.PosixRename("/Podcasts/new", file) == nil ||
			sc.Rename(name, "/move") == nil {
			t.Fatal("protected mutation", name)
		}
		if _, e = sc.Create("/Podcasts/../" + name[1:] + "/other"); e == nil {
			t.Fatal("dot path bypass")
		}
	}
	if e := sc.Rename("/Podcasts/new", "/outsideMusic"); e != nil {
		t.Fatal(e)
	}
	if e := sc.Remove("/outsideMusic"); e != nil {
		t.Fatal(e)
	}
}

func TestLocalProfiles(t *testing.T) {
	d := store(filepath.Join(t.TempDir(), "settings"))
	run := func(input string, args ...string) string {
		var out bytes.Buffer
		if err := d.command(args, bytes.NewBufferString(input), &out); err != nil {
			t.Fatal(args, err)
		}
		return out.String()
	}
	ssid := "53747564696f"
	psk := run("Only for tests", "--derive", ssid)
	if len(psk) != 64 || psk == run("Only for tests", "--derive", "00") {
		t.Fatal("SSID binding")
	}
	run(psk, "--remember", ssid)
	if run("", "--recall", ssid) != psk {
		t.Fatal("saved key")
	}
	run("", "--forget", ssid)
	if d.command([]string{"--recall", ssid}, bytes.NewReader(nil), io.Discard) == nil {
		t.Fatal("forget")
	}
	if d.command([]string{"--password"}, bytes.NewBufferString("short"), io.Discard) == nil {
		t.Fatal("accepted short password")
	}
	const custom = "SFTP Sample 2026!"
	run(custom, "--password")
	hash, err := d.customHash()
	if err != nil || len(hash) != 60 || bytes.Contains(hash, []byte(custom)) {
		t.Fatal("storage", err)
	}
	f := startWithHash(t, hash)
	if f.password != "CUSTOM" {
		t.Fatal("unexpected UI token")
	}
	if c, e := f.dial("Incorrect_1234"); e == nil {
		c.Close()
		t.Fatal("wrong custom password accepted")
	}
	c, e := f.dial(custom)
	if e != nil {
		t.Fatal(e)
	}
	c.Close()
	run("", "--temporary")
	if hash, e := d.customHash(); e != nil || hash != nil {
		t.Fatal("reset", e)
	}
}
