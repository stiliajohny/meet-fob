#!/usr/bin/env bash
# Interactive USB serial port detection for ESP-IDF flash/monitor.
set -euo pipefail

# xterm-256 foreground palette (no backgrounds; readable on black terminals)
C_RESET='\033[0m'
C_WHITE='\033[38;5;255m'
C_CYAN='\033[38;5;51m'
C_BLUE='\033[38;5;117m'
C_DIM='\033[38;5;245m'
C_GREEN='\033[38;5;82m'
C_RED='\033[38;5;203m'
C_BOLD='\033[1m'

# True if this Darwin cu.* path is a known non-MCU / trap device.
# Example: Anker webcams expose cu.usbmodem920D… and are easy to mis-select.
is_non_mcu_serial_port() {
	local port="${1}"
	local sn product

	case "${port}" in
		*Bluetooth* | *debug-console* | *Bluetooth-Incoming*)
			return 0
			;;
	esac

	# Webcam / audio gadgets often use long numeric usbmodem names; cross-check IOKit.
	if [ "$(uname -s)" = "Darwin" ] && command -v ioreg >/dev/null 2>&1; then
		sn="${port##*usbmodem}"
		sn="${sn##*usbserial}"
		if [ -n "${sn}" ] && [ "${sn}" != "${port}" ]; then
			product="$(
				ioreg -p IOUSB -l -w 0 2>/dev/null |
					awk -v sn="${sn}" '
						BEGIN { IGNORECASE=1 }
						$0 ~ sn { hit=1 }
						hit && /USB Product Name|kUSBProductString/ {
							gsub(/.*"|=|;.*/, "", $0)
							print $0
							exit
						}
					'
			)"
			case "${product}" in
				*[Ww]ebcam* | *[Cc]amera* | *[Aa]udio* | *[Hh]eadset* | *[Ss]peaker*)
					return 0
					;;
			esac
		fi
	fi
	return 1
}

# List candidate serial ports for the current OS (one path per line, sorted).
list_serial_ports() {
	if [ "$(uname -s)" = "Darwin" ]; then
		local pattern
		for pattern in /dev/cu.*; do
			[ -e "${pattern}" ] || continue
			if is_non_mcu_serial_port "${pattern}"; then
				continue
			fi
			printf '%s\n' "${pattern}"
		done | sort -u
	else
		local pattern
		for pattern in /dev/ttyUSB* /dev/ttyACM*; do
			[ -e "${pattern}" ] || continue
			printf '%s\n' "${pattern}"
		done | sort -u
	fi
}

# Lines in the current port list that are not in baseline.
ports_added_since() {
	local baseline="${1}"
	comm -23 \
		<(list_serial_ports | sort -u) \
		<(printf '%s\n' "${baseline}" | sort -u)
}

# Styled line on stderr.
ui_line() {
	printf '%b\n' "$1" >&2
}

# Print a step prompt (stderr).
ui_step() {
	local number="${1}"
	local title="${2}"
	local hint="${3}"

	ui_line ""
	ui_line "  ${C_CYAN}${C_BOLD}${number}${C_RESET}  ${C_WHITE}${C_BOLD}${title}${C_RESET}"
	ui_line "     ${C_DIM}${hint}${C_RESET}"
}

# Show a waiting indicator on stderr (single updating line).
ui_wait_start() {
	printf '  %bWaiting for device…%b' "${C_DIM}" "${C_RESET}" >&2
}

ui_wait_clear() {
	printf '\r\033[2K' >&2
}

# Show detected port(s) on stderr; plain PORT= lines on stdout.
ui_result() {
	local ports="${1}"
	local port

	ui_line ""
	ui_line "  ${C_GREEN}${C_BOLD}✓${C_RESET}  ${C_WHITE}${C_BOLD}Detected${C_RESET}"

	while IFS= read -r port; do
		[ -n "${port}" ] || continue
		ui_line "     ${C_BLUE}PORT=${C_RESET}${C_WHITE}${port}${C_RESET}"
		printf 'PORT=%s\n' "${port}"
	done <<EOF
${ports}
EOF

	ui_line ""
}

# List ports and exit (make list-ports).
run_list_mode() {
	local ports
	ports="$(list_serial_ports || true)"
	if [ -z "${ports}" ]; then
		ui_line "  ${C_DIM}(no ports found)${C_RESET}"
		return 0
	fi
	while IFS= read -r port; do
		[ -n "${port}" ] || continue
		ui_line "  ${C_BLUE}${port}${C_RESET}"
	done <<EOF
${ports}
EOF
}

# Poll until a new port appears compared to baseline, or timeout.
wait_for_added_port() {
	local baseline="${1}"
	local timeout_secs="${2:-60}"
	local tries=0
	local max_tries=$((timeout_secs * 2))

	ui_wait_start
	while [ "${tries}" -lt "${max_tries}" ]; do
		local added
		added="$(ports_added_since "${baseline}")"
		if [ -n "${added}" ]; then
			ui_wait_clear
			printf '%s\n' "${added}"
			return 0
		fi
		sleep 0.5
		tries=$((tries + 1))
	done
	ui_wait_clear
	return 1
}

# Interactive unplug/plug detection flow.
run_detect_mode() {
	local baseline added

	ui_line ""
	ui_line "  ${C_WHITE}${C_BOLD}USB port detection${C_RESET}"
	ui_step '①' 'Unplug the device' 'Press Enter when unplugged'
	read -r _

	baseline="$(list_serial_ports || true)"

	ui_step '②' 'Plug the device in' 'Watching for a new serial port'
	if ! added="$(wait_for_added_port "${baseline}" 60)"; then
		ui_line ""
		ui_line "  ${C_RED}${C_BOLD}✗${C_RESET}  ${C_WHITE}No port detected${C_RESET}"
		ui_line ""
		exit 1
	fi

	ui_result "${added}"
}

case "${1:-}" in
	--list | -l)
		run_list_mode
		;;
	--help | -h)
		printf 'Usage: %s [--list]\n' "$(basename "$0")" >&2
		;;
	"")
		run_detect_mode
		;;
	*)
		printf 'Unknown option: %s\n' "$1" >&2
		exit 2
		;;
esac
