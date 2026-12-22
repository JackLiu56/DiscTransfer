package main

import (
	"errors"
	"io"
	"io/fs"
	"os"
	"path"
	"strings"
	"sync"
	"sync/atomic"
	"time"
	"unicode/utf8"

	"github.com/pkg/sftp"
)

// All operations are relative to a single open directory, even after rename.
// The SFTP root is the pinned TF card inside a dedicated Linux chroot.
type share struct {
	root          *os.Root
	bytes         atomic.Uint64
	change        sync.Mutex
	initProtected sync.Once
	protected     []os.FileInfo
	policyError   bool
}

func (s *share) handlers() sftp.Handlers {
	return sftp.Handlers{FileGet: s, FilePut: s, FileCmd: s, FileList: s}
}

func safeInfo(fi os.FileInfo) bool {
	return (fi.IsDir() || fi.Mode().IsRegular()) && singleLink(fi)
}

// Protected top-level trees remain available for browsing and downloads.
// Compare both names and directory identities for FAT / DOS aliases.
var reserved = []string{
	"apps", "System Volume Information", "$RECYCLE.BIN", "RECYCLER",
	"lost+found", "LOST.DIR", "FOUND.000", ".Spotlight-V100",
	".Trashes", ".fseventsd", ".Trash-1000", ".TemporaryItems",
	"EFI", "boot", "System", "Android", "autorun.inf", "desktop.ini",
	".fiio", ".system",
}

func (s *share) writable(name string) bool {
	if name == "." {
		return false
	}
	top, _, _ := strings.Cut(name, "/")
	normalized := strings.TrimRight(top, ". ")
	if normalized == "" || strings.HasPrefix(normalized, "$") {
		return false
	}
	for _, r := range reserved {
		if strings.EqualFold(normalized, r) {
			return false
		}
	}
	s.initProtected.Do(func() {
		for _, r := range reserved {
			if info, e := s.root.Lstat(r); e == nil {
				s.protected = append(s.protected, info)
			} else if !errors.Is(e, fs.ErrNotExist) {
				s.policyError = true
			}
		}
	})
	if s.policyError {
		return false
	}
	st, err := s.root.Lstat(top)
	if err != nil {
		return errors.Is(err, fs.ErrNotExist)
	}
	for _, r := range s.protected {
		if os.SameFile(st, r) {
			return false
		}
	}
	return true
}

// The library resolves dot components against virtual "/", never the host.
// Reject links, device files, malformed names and multi-link regular files.
func (s *share) check(p string, create bool) (string, error) {
	if !utf8.ValidString(p) || len(p) > 1024 || strings.ContainsAny(p, "\\:\x00\r\n") || !strings.HasPrefix(p, "/") {
		return "", fs.ErrPermission
	}
	if p == "/" {
		return ".", nil
	}
	name := p[1:]
	if !fs.ValidPath(name) || strings.Count(name, "/") > 48 {
		return "", fs.ErrPermission
	}
	for i := 0; i <= len(name); i++ {
		if i != len(name) && name[i] != '/' {
			continue
		}
		info, err := s.root.Lstat(name[:i])
		if err != nil {
			if create && i == len(name) && errors.Is(err, fs.ErrNotExist) {
				break
			}
			return "", err
		}
		if !safeInfo(info) {
			return "", fs.ErrPermission
		}
	}
	return name, nil
}

type counted struct {
	*os.File
	bytes *atomic.Uint64
}

func (f counted) ReadAt(b []byte, off int64) (int, error) {
	n, err := f.File.ReadAt(b, off)
	f.bytes.Add(uint64(n))
	return n, err
}
func (f counted) WriteAt(b []byte, off int64) (int, error) {
	n, err := f.File.WriteAt(b, off)
	f.bytes.Add(uint64(n))
	return n, err
}

func (s *share) open(r *sftp.Request) (*counted, error) {
	p := r.Pflags()
	name, err := s.check(r.Filepath, p.Creat)
	if err != nil {
		return nil, err
	}
	if name == "." || (p.Write && !s.writable(name)) || (!p.Write && (p.Creat || p.Trunc || p.Append)) {
		return nil, fs.ErrPermission
	}
	mode := os.O_RDONLY
	if p.Write {
		mode = os.O_WRONLY
	}
	if p.Read && p.Write {
		mode = os.O_RDWR
	}
	if p.Creat {
		mode |= os.O_CREATE
	}
	if p.Excl {
		mode |= os.O_EXCL
	}
	if p.Trunc {
		mode |= os.O_TRUNC
	}
	// SFTP clients provide the write offset, including for resumed uploads.
	f, err := s.root.OpenFile(name, mode, 0644)
	if err != nil {
		return nil, err
	}
	if st, e := f.Stat(); e != nil || !st.Mode().IsRegular() || !safeInfo(st) {
		f.Close()
		return nil, fs.ErrPermission
	}
	return &counted{f, &s.bytes}, nil
}
func (s *share) Fileread(r *sftp.Request) (io.ReaderAt, error)           { return s.open(r) }
func (s *share) Filewrite(r *sftp.Request) (io.WriterAt, error)          { return s.open(r) }
func (s *share) OpenFile(r *sftp.Request) (sftp.WriterAtReaderAt, error) { return s.open(r) }

func (s *share) Filecmd(r *sftp.Request) error {
	s.change.Lock()
	defer s.change.Unlock()
	name, err := s.check(r.Filepath, r.Method == "Mkdir")
	if err != nil {
		return err
	}
	if !s.writable(name) {
		return fs.ErrPermission
	}
	switch r.Method {
	case "Mkdir":
		return s.root.Mkdir(name, 0755)
	case "Rmdir", "Remove":
		st, e := s.root.Lstat(name)
		if e != nil {
			return e
		}
		if st.IsDir() != (r.Method == "Rmdir") {
			return fs.ErrPermission
		}
		return s.root.Remove(name)
	case "Rename", "PosixRename":
		dst, e := s.check(r.Target, true)
		if e != nil {
			return e
		}
		if !s.writable(dst) {
			return fs.ErrPermission
		}
		if r.Method == "Rename" {
			if _, e = s.root.Lstat(dst); !errors.Is(e, fs.ErrNotExist) {
				return fs.ErrExist
			}
		}
		return s.root.Rename(name, dst)
	case "Setstat":
		flags, st := r.AttrFlags(), r.Attributes()
		if st == nil || flags.UidGid || flags.Permissions {
			return sftp.ErrSSHFxOpUnsupported
		}
		if flags.Size {
			if st.Size > 1<<42 {
				return fs.ErrInvalid
			}
			f, e := s.root.OpenFile(name, os.O_WRONLY, 0)
			if e != nil {
				return e
			}
			defer f.Close()
			if e = f.Truncate(int64(st.Size)); e != nil {
				return e
			}
		}
		if flags.Acmodtime {
			return s.root.Chtimes(name, time.Unix(int64(st.Atime), 0), time.Unix(int64(st.Mtime), 0))
		}
		return nil
	}
	return sftp.ErrSSHFxOpUnsupported
}
func (s *share) PosixRename(r *sftp.Request) error { return s.Filecmd(r) }

// Read one directory batch at a time, including on very large music cards.
type directory struct {
	mu   sync.Mutex
	dir  *os.File
	name string
	s    *share
}

func (d *directory) Close() error { return d.dir.Close() }
func (d *directory) ListAt(out []os.FileInfo, _ int64) (int, error) {
	d.mu.Lock()
	defer d.mu.Unlock()
	n := 0
	for n < len(out) {
		names, err := d.dir.Readdirnames(len(out) - n)
		for _, base := range names {
			if !utf8.ValidString(base) || strings.ContainsAny(base, "\\:\r\n") {
				continue
			}
			st, e := d.s.root.Lstat(path.Join(d.name, base))
			if e == nil && safeInfo(st) {
				out[n] = st
				n++
			}
		}
		if err != nil {
			return n, err
		}
	}
	return n, nil
}

type entry struct{ info os.FileInfo }

func (e entry) ListAt(out []os.FileInfo, off int64) (int, error) {
	if off != 0 || len(out) == 0 {
		return 0, io.EOF
	}
	out[0] = e.info
	return 1, nil
}
func (s *share) Filelist(r *sftp.Request) (sftp.ListerAt, error) {
	name, err := s.check(r.Filepath, false)
	if err != nil {
		return nil, err
	}
	st, err := s.root.Lstat(name)
	if err != nil {
		return nil, err
	}
	switch r.Method {
	case "Stat", "Lstat":
		return entry{st}, nil
	case "List":
		if !st.IsDir() {
			return nil, fs.ErrInvalid
		}
		f, err := s.root.Open(name)
		if err != nil {
			return nil, err
		}
		return &directory{dir: f, name: name, s: s}, nil
	}
	return nil, sftp.ErrSSHFxOpUnsupported
}
