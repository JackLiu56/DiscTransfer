package main

import (
	"crypto/ed25519"
	"crypto/rand"
	"crypto/subtle"
	"encoding/base32"
	"errors"
	"fmt"
	"io"
	"net"
	"sync"
	"sync/atomic"
	"time"

	"github.com/pkg/sftp"
	"golang.org/x/crypto/bcrypt"
	"golang.org/x/crypto/ssh"
)

const port = "2222"
const user = "disc"

type service struct {
	files                 *share
	config                *ssh.ServerConfig
	password, fingerprint string
	clients               atomic.Int32
}

func newService(files *share) (*service, error) {
	return configuredService(files, nil)
}

func configuredService(files *share, hash []byte) (*service, error) {
	_, private, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		return nil, err
	}
	key, err := ssh.NewSignerFromKey(private)
	if err != nil {
		return nil, err
	}
	var seed [8]byte
	if _, err = rand.Read(seed[:]); err != nil {
		return nil, err
	}
	// Twelve random base32 symbols (60 bits). Hyphens are literal.
	token := base32.NewEncoding("ABCDEFGHJKLMNPQRSTUVWXYZ23456789").EncodeToString(seed[:])
	pass := token[:4] + "-" + token[4:8] + "-" + token[8:12]
	if hash != nil {
		pass = "CUSTOM"
	}
	supported := ssh.SupportedAlgorithms()
	cfg := &ssh.ServerConfig{
		Config: ssh.Config{
			KeyExchanges: []string{ssh.KeyExchangeCurve25519},
			Ciphers:      supported.Ciphers, MACs: supported.MACs,
		},
		MaxAuthTries: 3,
		PasswordCallback: func(c ssh.ConnMetadata, presented []byte) (*ssh.Permissions, error) {
			ok := false
			if hash == nil {
				ok = subtle.ConstantTimeCompare(presented, []byte(pass)) == 1
			} else if validSecret(presented, 10, 64) {
				ok = bcrypt.CompareHashAndPassword(hash, presented) == nil
			}
			if c.User() != user || !ok {
				time.Sleep(450 * time.Millisecond)
				return nil, errors.New("authentication failed")
			}
			return &ssh.Permissions{}, nil
		},
	}
	cfg.AddHostKey(key)
	return &service{files: files, config: cfg, password: pass, fingerprint: ssh.FingerprintSHA256(key.PublicKey())}, nil
}

// Enforce a hard handshake deadline, then an idle timeout on input.
type connection struct {
	net.Conn
	active atomic.Bool
}

func (c *connection) Read(p []byte) (int, error) {
	if c.active.Load() {
		c.SetReadDeadline(time.Now().Add(5 * time.Minute))
	}
	return c.Conn.Read(p)
}

func (s *service) serveConn(raw net.Conn) {
	defer raw.Close()
	c := &connection{Conn: raw}
	c.SetDeadline(time.Now().Add(20 * time.Second))
	sshConn, channels, requests, err := ssh.NewServerConn(c, s.config)
	if err != nil {
		return
	}
	defer sshConn.Close()
	go ssh.DiscardRequests(requests)
	// One SFTP subsystem on one session per TCP connection.
	for next := range channels {
		if next.ChannelType() != "session" {
			next.Reject(ssh.Prohibited, "SFTP only")
			continue
		}
		ch, reqs, err := next.Accept()
		if err != nil {
			return
		}
		defer ch.Close()
		go func() {
			for extra := range channels {
				extra.Reject(ssh.Prohibited, "One session only")
			}
		}()
		for req := range reqs {
			var msg struct{ Name string }
			if req.Type != "subsystem" || ssh.Unmarshal(req.Payload, &msg) != nil || msg.Name != "sftp" {
				req.Reply(false, nil)
				continue
			}
			if req.Reply(true, nil) != nil {
				return
			}
			c.active.Store(true)
			c.SetDeadline(time.Time{})
			c.SetReadDeadline(time.Now().Add(5 * time.Minute))
			go ssh.DiscardRequests(reqs)
			s.clients.Add(1)
			defer s.clients.Add(-1)
			rs := sftp.NewRequestServer(ch, s.files.handlers())
			if err := rs.Serve(); err == nil || errors.Is(err, io.EOF) {
				ch.CloseWrite()
				ch.SendRequest("exit-status", false, ssh.Marshal(struct{ Status uint32 }{0}))
			}
			rs.Close()
			// Give clients time to acknowledge the channel close before TCP EOF.
			done := make(chan struct{})
			go func() { sshConn.Wait(); close(done) }()
			select {
			case <-done:
			case <-time.After(2 * time.Second):
			}
			return
		}
		return
	}
}

// The UI owns the control pipe. Closing it cancels pending handshakes,
// active transfers and the listener. Never log the READY record.
func (s *service) run(l net.Listener, control io.Reader, status io.Writer) error {
	if err := sftp.SetSFTPExtensions("posix-rename@openssh.com"); err != nil {
		return err
	}
	if _, err := fmt.Fprintf(status, "READY\t%s\t%s\n", s.password, s.fingerprint); err != nil {
		return err
	}
	finished := make(chan struct{})
	var wg sync.WaitGroup
	defer wg.Wait()
	defer close(finished)
	defer l.Close()
	go func() {
		var b [1]byte
		control.Read(b[:])
		l.Close()
	}()
	go func() {
		tick := time.NewTicker(time.Second)
		defer tick.Stop()
		last := time.Now()
		for {
			select {
			case <-finished:
				return
			case now := <-tick.C:
				rate := float64(s.files.bytes.Swap(0)) / now.Sub(last).Seconds()
				last = now
				if _, err := fmt.Fprintf(status, "STAT\t%d\t%d\n", s.clients.Load(), uint64(rate)); err != nil {
					l.Close()
					return
				}
			}
		}
	}()
	// One browser connection plus up to two FileZilla transfer connections.
	slots := make(chan struct{}, 3)
	for {
		raw, err := l.Accept()
		if err != nil {
			if errors.Is(err, net.ErrClosed) {
				return nil
			}
			return err
		}
		select {
		case slots <- struct{}{}:
			wg.Add(1)
			go func() {
				defer wg.Done()
				defer func() { <-slots }()
				done := make(chan struct{})
				defer close(done)
				go func() {
					select {
					case <-finished:
						raw.Close()
					case <-done:
					}
				}()
				s.serveConn(raw)
			}()
		default:
			raw.Close()
		}
	}
}
