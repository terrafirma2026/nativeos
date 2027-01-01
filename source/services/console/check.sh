#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
source ./fixture.sh -DCHECK_TINYCC_STORE
start_server
client -i good lab@192.0.2.2 status | grep 'Desktop | core 0 active clock 3100 MHz'
client -i good lab@192.0.2.2 nvme | grep 'NVMe 15b7:5030'
client -i good lab@192.0.2.2 'store list' >storeout
grep -q 'elapsed | installed none' storeout
grep -q 'counter | installed none' storeout
grep -q 'alc255 | installed none' storeout
grep -q 'hdafilter | installed none' storeout
check_compiler(){
    client -i good lab@192.0.2.2 "store $1" >storeout
    tr -d '\r' <storeout | grep -Fx "tinycc | installed $2 | available v1"
}
check_compiler list v1
check_compiler 'remove tinycc' none
check_compiler list none
check_compiler 'install tinycc' v1
check_compiler 'update tinycc' v1
for cmd in 'install tinycc extra' 'remove tinycc2' 'update TinyCC' 'remove ../tinycc';do
    if client -i good lab@192.0.2.2 "store $cmd" >storeout;then exit 1;else test "$?" = 127;fi
done
check_compiler list v1
echo 'PASS TinyCC Store list, remove, reinstall, update and exact command matching'
if client -i good lab@192.0.2.2 'store install hdafilter' >storeout; then exit 1; else test "$?" = 1; fi
if client -i good lab@192.0.2.2 'store install alc255' >storeout; then exit 1; else test "$?" = 1; fi
grep -q 'No catalogue' storeout
if client -i good lab@192.0.2.2 'store install elapsed' >storeout; then exit 1; fi
grep -q 'No catalogue' storeout
if client -i good lab@192.0.2.2 'store remove ../file' >storeout; then exit 1; else test "$?" = 127; fi
echo 'PASS Store SSH listing, unavailable package and invalid command handling'
client -i good lab@192.0.2.2 fs | grep 'Native.efi 268928 bytes CRC32 dd76d266'
check_console
grep -q 'NativeOS .*type help' out
! grep -Eq 'OptiPlex|Dell' out || exit 1
client -i good lab@192.0.2.2 fs | grep -F 'NVMe | /workspace | offline'
if client -i good lab@192.0.2.2 write test demo;then exit 1;fi
# Updates return only the verified variable. A separate live query still
# enumerates the entries. This server uses in-memory EFI fixtures.
client -i good lab@192.0.2.2 boot next 0001 >bootout
grep 'BootNext 0001' bootout
if grep -q 'BootOrder' bootout; then exit 1; fi
client -i good lab@192.0.2.2 boot verify >bootout
grep 'BootOrder 0000 0001' bootout
grep 'BootNext 0001' bootout
grep 'Boot0001 active T' bootout
client -i good lab@192.0.2.2 boot clear-next | grep 'BootNext unset'
client -i good lab@192.0.2.2 boot order 0001 0000 | grep 'BootOrder 0001 0000'
client -i good lab@192.0.2.2 boot list | grep 'BootOrder 0001 0000'
client -i good lab@192.0.2.2 reboot | grep Restarting
echo PASS
client -i good lab@192.0.2.2 cpu >cpuinfo
grep '16 cores / 32 threads detected | 32 online' cpuinfo
grep 'Desktop active average 2800 MHz' cpuinfo
grep 'Turbo Boost enabled | enabled at boot, verified' cpuinfo
grep 'SpeedStep at boot 12x | requested 31x | readback 31x (verified)' cpuinfo
client -i good lab@192.0.2.2 freq 50% | grep 'Target 1600 MHz'
client -i good lab@192.0.2.2 freq 2400 | grep 'Target 2400 MHz'
for value in 0 0% 101% 799 2150 3200 -100 +900 4294967296 invalid; do
 if client -i good lab@192.0.2.2 freq "$value"; then exit 1; else test "$?" = 2;fi
done
client -i good lab@192.0.2.2 freq | grep 'Target 2400 MHz'
printf 'freq 1200\nfreq max\nfreq\nexit\n' | client -i good lab@192.0.2.2 > speed
grep 'Target 1200 MHz' speed
test "$(grep -c 'Target 3100 MHz' speed)" = 2
client -i good lab@192.0.2.2 irq >irqs
grep -F 'Core 0 always awake | IRQ waits 0 | idle 0 ms | fallback waits 0' irqs
grep 'core 0 12 | core 1 1 | core 2 3 | core 3 7' irqs
grep 'Core 0 foreground IRQs enabled | device and worker interrupts while active 73' irqs
grep 'worker reply IRQs 16' irqs
grep -F 'Timer callbacks 91 | late last 25 ticks (10 ns) | max 1250 ticks (500 ns) | max callback I/O test' irqs
client -i good lab@192.0.2.2 dma >dma
grep -F 'Workspace NVMe reads | core 0' dma
grep -F 'Core 1 | Q2 | ready | IRQ 13 | reads 4294967297' dma
grep -F 'Core 2 | Q3 | busy' dma
grep -F 'Core 3 | Q4 | faulted' dma
client -i good lab@192.0.2.2 dma reads 1 | grep -F 'Workspace NVMe reads | core 1'
client -i good lab@192.0.2.2 dma desktop 0 | grep -F 'core 1 default | desktop 0 | remote 1'
client -i good lab@192.0.2.2 dma remote 0 | grep -F 'core 1 default | desktop 0 | remote 0'
client -i good lab@192.0.2.2 dma desktop 1 | grep -F 'core 1 default | desktop 1 | remote 0'
for cmd in 'dma reads 2' 'dma reads 3' 'dma desktop 2' 'dma remote 3';do
 if client -i good lab@192.0.2.2 "$cmd";then exit 1;else test "$?" = 1;fi
done
for cmd in 'dma reads' 'dma reads 4' 'dma reads 01' 'dma reads 0 now' 'dma writes 0' 'dma desktop 00' 'dma remote 2 now';do
 if client -i good lab@192.0.2.2 "$cmd";then exit 1;else test "$?" = 127;fi
done
client -i good lab@192.0.2.2 dma | grep -F 'core 1 default | desktop 1 | remote 0'
client -i good lab@192.0.2.2 dma reads 0 | grep -F 'core 0 default | desktop 0 | remote 0'
echo 'PASS explicit NVMe queue selection, rejection and 64-bit counters'
client -i good lab@192.0.2.2 cores | grep 'Core 0 | APIC 0 | console'
for cmd in 'core 0 stop' 'core 32 start' 'core +1' 'core 256' 'core 1 start bad' 'core 2 stop extra' 'core 255'; do
 if client -i good lab@192.0.2.2 "$cmd"; then exit 1; else test "$?" = 2;fi
done
client -i good lab@192.0.2.2 core 31 start | grep 'Core 31 | APIC 62 | xorshift'
client -i good lab@192.0.2.2 cores >cpus
test "$(grep -c '^Core ' cpus)" = 32
grep 'Core 31 | APIC 62 | xorshift' cpus
client -i good lab@192.0.2.2 core 31 stop | grep 'Core 31 | APIC 62 | idle'
client -i good lab@192.0.2.2 core 4 start | grep 'Core 4 | APIC 8 | xorshift'
client -i good lab@192.0.2.2 core 4 stop | grep 'Core 4 | APIC 8 | idle'
client -i good lab@192.0.2.2 core 1 start | grep xorshift
if client -i good lab@192.0.2.2 core 1 benchmark;then exit 1; else test "$?" = 1;fi
printf 'core 2 start fir\ncore 3 benchmark\ncores\ncore 1 stop\ncore 2 stop\ncore 3 stop\nexit\n' | client -i good lab@192.0.2.2 > jobs
grep 'Core 2 | APIC 4 | FIR filter' jobs
grep 'Core 3 | APIC 6 | benchmark' jobs
grep -F 'FIR | 1024 samples | 100 ms | 10240 samples/s | longest 1024-sample block 1000000 ns | result 00000000' jobs
grep -F 'Runs for 1 second. Read with core 3 status.' jobs
test "$(grep -c 'idle' jobs)" = 31
echo "PASS worker command validation, core 0 protection and independent jobs"
echo "PASS live frequency query, changes, rejection and max"
client -i good lab@192.0.2.2 'io test' | grep -F 'Read pair resumed after service'
echo 'PASS pending read pairs yield to pump without an idle wait'
client -i good lab@192.0.2.2 temp >thermal
grep 'Boot core 43 C | 57 C to TjMax' thermal
grep 'Package unavailable' thermal
client -i good lab@192.0.2.2 jitter >gaps
grep -F '997 live timer samples in 100.000 ms | 3 missed periods' gaps
grep 'Deadline lateness' gaps
grep 'median 20 ns | p99 5000 ns' gaps
grep 'Max 10000 ns (25000 TSC ticks)' gaps
grep 'SMIs during sample 2' gaps
echo 'PASS telemetry over SSH'
client -i good lab@192.0.2.2 irq callback >irq-callback
grep -F 'Deadline to callback | 965 samples | Median 800 ticks (320 ns) | p99 1600 ticks (640 ns) | max 2000 ticks (800 ns)' irq-callback
grep -F 'Callbacks 965 | paired 945 | direct 13 | early 6 | unstamped 1 | missed periods 35' irq-callback
grep -F 'timer IRQ to callback while awake | 945 samples in 100001 us' irq-callback
client -i good lab@192.0.2.2 irq direct >irq-direct
grep -F 'Callbacks 965 | paired 945 | foreground 13 | early 6 | unstamped 1 | missed periods 35' irq-direct
grep -F 'timer IRQ to direct callback | 945 samples in 100001 us' irq-direct
client -i good lab@192.0.2.2 irq latency >irq-latency
grep -F 'timer IRQ to foreground while awake | 945 samples in 100001 us' irq-latency
grep -F 'Median 500 ticks (200 ns) | p99 1550 ticks (620 ns) | max 1830 ticks (732 ns)' irq-latency
echo 'PASS paired timer wake reporting over SSH'
client -i good lab@192.0.2.2 limits >limits
grep 'Live limits | 100/100 samples' limits
grep 'External PROCHOT limit 0 ' limits
grep 'PL1 17 | PL2 0' limits
grep 'Live reasons OR 0x0400 | sticky log 0x0001' limits
echo 'PASS alternate-stack TCP progress during SSH telemetry waits'
