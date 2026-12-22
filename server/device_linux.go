package main

import (
	"fmt"
	"net"
	"os"
	"runtime"
	"runtime/debug"
	"strings"
	"syscall"
	"unsafe"
)

const card = "/tmp/sdcard"

// Set by the Makefile from VERSION.
var version = "dev"

func singleLink(st os.FileInfo) bool {
	return st.IsDir() || st.Sys().(*syscall.Stat_t).Nlink == 1
}

func mounted() bool {
	data, err := os.ReadFile("/proc/self/mountinfo")
	if err != nil {
		return false
	}
	found := false
	for _, line := range strings.Split(string(data), "\n") {
		f := strings.Fields(line)
		if len(f) < 6 {
			continue
		}
		if f[4] == card && f[3] == "/" {
			found = true
		}
		if strings.HasPrefix(f[4], card+"/") {
			return false
		}
	}
	return found
}

// Drop Linux capabilities on every runtime thread after entering the jail.
// A FAT mount may be owned by UID 0, so retain only the directory owner's
// ordinary file access. No new privileges can be acquired through exec.
func confine(owner syscall.Stat_t) error {
	const prSetNoNewPrivs = 38
	if _, _, e := syscall.AllThreadsSyscall6(syscall.SYS_PRCTL, prSetNoNewPrivs, 1, 0, 0, 0, 0); e != 0 {
		return e
	}
	if os.Geteuid() == 0 {
		if err := syscall.Setgroups(nil); err != nil {
			return err
		}
		if err := syscall.Setgid(int(owner.Gid)); err != nil {
			return err
		}
		if owner.Uid != 0 {
			if err := syscall.Setuid(int(owner.Uid)); err != nil {
				return err
			}
		}
	}
	// Linux capability ABI version 3, two sets of three zero bitmasks.
	header := [2]uint32{0x20080522, 0}
	var caps [6]uint32
	if _, _, e := syscall.AllThreadsSyscall(syscall.SYS_CAPSET, uintptr(unsafe.Pointer(&header)), uintptr(unsafe.Pointer(&caps)), 0); e != 0 {
		return e
	}
	var limit syscall.Rlimit
	if err := syscall.Getrlimit(syscall.RLIMIT_NOFILE, &limit); err != nil {
		return err
	}
	if limit.Cur > 192 {
		limit.Cur = 192
		return syscall.Setrlimit(syscall.RLIMIT_NOFILE, &limit)
	}
	return nil
}

// Pin the direct TF card mount. Never fall back to the system root.
func enterCard() (*os.Root, error) {
	if !mounted() {
		return nil, os.ErrPermission
	}
	flags := syscall.O_DIRECTORY | syscall.O_NOFOLLOW | syscall.O_CLOEXEC | syscall.O_RDONLY
	base, err := syscall.Open(card, flags, 0)
	if err != nil {
		return nil, err
	}
	defer syscall.Close(base)
	var parent, sd syscall.Stat_t
	if syscall.Stat("/tmp", &parent) != nil || syscall.Fstat(base, &sd) != nil || sd.Dev == parent.Dev {
		return nil, os.ErrPermission
	}
	if !mounted() {
		return nil, os.ErrPermission
	}
	if err = syscall.Fchdir(base); err != nil {
		return nil, err
	}
	if err = syscall.Chroot("."); err != nil {
		return nil, err
	}
	if err = syscall.Chdir("/"); err != nil {
		return nil, err
	}
	if err = confine(sd); err != nil {
		return nil, err
	}
	return os.OpenRoot("/")
}

func wifiAddress(ip string) bool {
	iface, err := net.InterfaceByName("wlan0")
	if err != nil || iface.Flags&net.FlagUp == 0 {
		return false
	}
	addresses, err := iface.Addrs()
	if err != nil {
		return false
	}
	for _, addr := range addresses {
		v, _, err := net.ParseCIDR(addr.String())
		if err == nil && v.To4() != nil && v.String() == ip && v.IsGlobalUnicast() {
			return true
		}
	}
	return false
}

func device() string {
	if len(os.Args) != 2 || !wifiAddress(os.Args[1]) {
		return "Check Wi-Fi"
	}
	runtime.GOMAXPROCS(2)
	debug.SetMemoryLimit(20 << 20)
	syscall.Umask(0022)
	hash, err := store(settingsDir).customHash()
	if err != nil {
		return "Check SFTP password settings"
	}
	s, err := configuredService(&share{}, hash)
	if err != nil {
		return "Key generation failed"
	}
	root, err := enterCard()
	if err != nil {
		return "Cannot isolate TF card"
	}
	defer root.Close()
	s.files.root = root
	l, err := net.Listen("tcp4", net.JoinHostPort(os.Args[1], port))
	if err != nil {
		return "Cannot listen on 2222"
	}
	defer l.Close()
	if s.run(l, os.Stdin, os.Stdout) != nil {
		return "SFTP stopped unexpectedly"
	}
	return ""
}
func main() {
	if len(os.Args) == 2 && os.Args[1] == "--version" {
		fmt.Println("DiscTransfer SFTP", version)
		return
	}
	if len(os.Args) > 1 && strings.HasPrefix(os.Args[1], "--") {
		syscall.Umask(0077)
		if store(settingsDir).command(os.Args[1:], os.Stdin, os.Stdout) != nil {
			os.Exit(1)
		}
		return
	}
	if msg := device(); msg != "" {
		fmt.Printf("ERROR\t%s\n", msg)
		os.Exit(1)
	}
}
