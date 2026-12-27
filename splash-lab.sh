#!/bin/sh
# UNDERDOG SPLASH LAB 0.3.1 launcher wrapper.
# MPC OS 3.11 runs this script (launcher.json file32/file64) as root.
# The card may be FAT/exFAT without exec permission, so copy the static
# binary to /tmp, stop the MPC app, run Splash Lab, then restart MPC.
D="${AZ0X_SCRIPT_SRCDIR:-$(cd "$(dirname "$0")" && pwd)}"
exec >>"$D/splash-lab-launcher.log" 2>&1
echo "SPLASH LAB 0.3.1 launcher $(date) folder=$D arch=$(uname -m)"
case "$(uname -m)" in
  aarch64|arm64) BIN=splash-lab-arm64 ;;
  *) BIN=splash-lab-arm32 ;;
esac
if [ ! -f "$D/$BIN" ]; then echo "missing $BIN"; exit 1; fi
RUN=/tmp/splash-lab-run
rm -rf "$RUN"; mkdir -p "$RUN" || exit 1
cp "$D/$BIN" "$RUN/splash-lab" || { echo "copy to /tmp failed"; exit 1; }
chmod 755 "$RUN/splash-lab"
export SPLASH_LAB_APPDIR="$D"
restart_mpc() {
  rm -rf "$RUN"
  cd /; exec >/dev/null 2>&1; sync; sleep 1
  systemctl start acvs.service
}
echo "stopping MPC app"
systemctl stop acvs.service
trap restart_mpc EXIT
i=0; while [ $i -lt 10 ]; do systemctl is-active --quiet acvs.service || break; sleep 1; i=$((i+1)); done
echo "running Splash Lab ($BIN)"
"$RUN/splash-lab"
echo "Splash Lab ended code $?"
