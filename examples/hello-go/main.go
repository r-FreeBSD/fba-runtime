package main

import (
	"fmt"
	"net"
	"os"
	"strconv"
	"strings"
	"syscall"
	"time"
)

func connects(address string) bool {
	connection, err := net.DialTimeout("tcp4", address, 700*time.Millisecond)
	if err != nil {
		return false
	}
	connection.Close()
	return true
}

func main() {
	jailed, err := syscall.SysctlUint32("security.jail.jailed")
	if err != nil || jailed != 1 || os.Getuid() == 0 {
		panic("ordinary jailed user required")
	}
	for _, path := range []string{"/dev/pf", "/tmp/fba-language-host-canary"} {
		if _, err := os.Stat(path); !os.IsNotExist(err) {
			panic("host path exposed or unexpected error")
		}
	}
	count := 0
	data, err := os.ReadFile("counter")
	if err == nil {
		count, err = strconv.Atoi(strings.TrimSpace(string(data)))
		if err != nil || count < 0 || count == int(^uint(0)>>1) {
			panic("invalid counter")
		}
	} else if !os.IsNotExist(err) {
		panic(err)
	}
	count++
	if err := os.WriteFile("counter", []byte(strconv.Itoa(count)+"\n"), 0600); err != nil {
		panic(err)
	}
	tcp := 0
	if connects("1.1.1.1:443") {
		tcp = 1
	}
	if connects("10.253.0.1:22") || connects("169.254.169.254:80") {
		panic("private network exposed")
	}
	network := os.Getenv("FBA_NETWORK")
	if network == "" {
		panic("FBA permission environment missing")
	}
	fmt.Printf("language=Go uid=%d jailed=%d network=%s tcp=%d private=denied counter=%d\n",
		os.Getuid(), jailed, network, tcp, count)
}
