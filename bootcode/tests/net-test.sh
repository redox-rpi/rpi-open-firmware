#!/bin/bash
# Host test for net.c's TFTP client against a simulated server
# (net-host.c): plain blocks, windows, IP fragments in and out of order, a
# lost fragment, 64 KB blocks and the 16-bit block counter's wrap; every
# loaded file must equal the original. Runs twice: the 3B+ path (LAN7800)
# and the Zero 2 W path (RTL8152). Needs gcc.
#   bootcode/tests/net-test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
gcc -std=c11 -O1 -Wall -Wno-unused-function -D__VIDEOCORE4__ -I"$here/.." -isystem "$here/../.." \
	-isystem "$here/../../vc4_include" -o "$t/net-host" "$here/net-host.c"
"$t/net-host" | grep -v '^tftp: '
echo "Zero 2 W (RTL8152 calls):"
NET_ZERO=1 "$t/net-host" | grep -v '^tftp: '

# ---- against real servers on 127.0.0.1 (#120) ----
# tftpd-hpa (the build host's server: blksize and tsize, no windowsize) and
# tests/tftp-server.py (with windowsize), each as this user on a free port,
# stopped at the end. Skipped with a line when in.tftpd is not installed.
mkdir -p "$t/root"
head -c 3000003 /dev/urandom > "$t/root/f.bin"
free_port() { python3 -c 'import socket; s=socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'; }
pids=()
trap 'kill "${pids[@]}" 2>/dev/null; rm -rf "$t"' EXIT
if [ -x /usr/sbin/in.tftpd ]; then
	p=$(free_port)
	/usr/sbin/in.tftpd -L -a "127.0.0.1:$p" -u "$(id -un)" "$t/root" &
	pids+=($!)
	sleep 0.3
	"$t/net-host" --server tftpd-hpa "$p" "$t/root/f.bin" | grep -v '^tftp: '
else
	echo "skip tftpd-hpa: /usr/sbin/in.tftpd not installed"
fi
p=$(free_port)
python3 "$here/tftp-server.py" "$t/root" "$p" > "$t/py.log" 2>&1 &
pids+=($!)
sleep 0.5
"$t/net-host" --server tftp-server.py "$p" "$t/root/f.bin" f.bin | grep -v '^tftp: '
