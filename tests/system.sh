# Read by other tests: starts stand-ins for the system services and CUPS. "$sys" holds what they were asked for.
sys=$(mktemp -d); mkdir -p "$sys/bin"
printf 'system default destination: Office\ndevice for Office: ipp://office.local/ipp/print\nOffice-7  ana  20480  today\nprinter Office now printing Office-7.  enabled since today\n\tDescription: Office Laser\n' > "$sys/printers"
printf '#!/bin/sh\ncat "%s/printers"\n' "$sys" > "$sys/bin/lpstat"
printf '#!/bin/sh\necho "lpoptions $*" >> "%s/calls"\nprintf "PageSize/Media Size: *A4 Letter\\nDuplex/2-Sided Printing: *None DuplexNoTumble\\n"\n' "$sys" > "$sys/bin/lpoptions"
printf '#!/bin/sh\necho "cancel $*" >> "%s/calls"; sed -i "/^$1 /d" "%s/printers"\n' "$sys" "$sys" > "$sys/bin/cancel"
chmod +x "$sys/bin/"*; export PATH="$sys/bin:$PATH" CUPS_SERVER=test
python3 tests/system.py "$sys" > "${LOGS:-/tmp}/system${TAG:-}.log" 2>&1 & mock=$!
for i in $(seq 50); do [ -e "$sys/address" ] && break; sleep 0.1; done
export DBUS_SYSTEM_BUS_ADDRESS=$(cat "$sys/address"); touch "$sys/calls"
