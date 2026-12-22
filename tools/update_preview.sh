#!/usr/bin/env bash
# Temporary (work branch only, not for main): screenshots of the update notice on simulators.
set -euo pipefail
app=$(find build-sim -type d -name AtlanRuntime.app -path '*Debug-iphonesimulator*' | head -1)
test -n "$app"
bundle=com.hanggok.atlan
mkdir -p shots
pick() {  # the first available simulator whose name starts with $1 and contains $2
  xcrun simctl list devices available -j | python3 -c "
import json, sys
found = [x for runtime, devices in json.load(sys.stdin)['devices'].items() if 'iOS' in runtime for x in devices
         if x['name'].startswith(sys.argv[1]) and sys.argv[2] in x['name']]
print(found[-1]['udid'] if found else '')" "$1" "$2"
}
phone=$(pick iPhone Pro); [ -n "$phone" ] || phone=$(pick iPhone "")
pad=$(pick iPad Air); [ -n "$pad" ] || pad=$(pick iPad "")
xcrun simctl list devices available | grep -E "$phone|$pad" || true
with_notes='{"version_name":"0.1.0-abc1234","commit":"abc1234","build_version":"1","date":"2099-01-01T03:00:00Z","ipa":"atlan-abc1234-1.ipa","bytes":3145728,"notes":"- 새 버전이 나오면 런처에서 알려 주고 바뀐 점을 보여 줍니다.\n- 설정 › 일반 › 업데이트에서 새 버전을 직접 확인할 수 있습니다.\n- 차선 이탈 경고가 터널을 나온 직후에 잘못 울리던 문제를 고쳤습니다.\n- 노치 밑 지도가 가로 방향을 바꾼 뒤에도 바로 이어집니다.\n- 안내 음성이 나올 때 음악 소리가 더 부드럽게 줄어듭니다.\n- 직진 중 프레임 낮추기를 켠 상태에서 회전 안내가 늦게 뜨던 문제를 고쳤습니다.\n- Turbo GPS 화면의 위성 수 표시를 원래 기기와 같게 맞췄습니다.\n- 지도 폴더가 iCloud Drive에 있을 때 시작이 느리던 문제를 줄였습니다."}'
no_notes='{"version_name":"0.1.0-abc1234","commit":"abc1234","build_version":"1","date":"2099-01-01T03:00:00Z","ipa":"atlan-abc1234-1.ipa","bytes":3145728,"notes":""}'
shoot() {  # device name orientation appearance document
  local device=$1 name=$2 orientation=$3 appearance=$4 document=$5
  plutil -replace UISupportedInterfaceOrientations -json "[\"$orientation\"]" "$app/Info.plist"
  plutil -replace 'UISupportedInterfaceOrientations~ipad' -json "[\"$orientation\"]" "$app/Info.plist"
  codesign --force --sign - "$app" >/dev/null 2>&1 || true
  xcrun simctl install "$device" "$app"
  local data; data=$(xcrun simctl get_app_container "$device" "$bundle" data)
  mkdir -p "$data/Library/Application Support"
  printf '%s' "$document" > "$data/Library/Application Support/app_update.json"
  xcrun simctl ui "$device" appearance "$appearance"
  xcrun simctl launch "$device" "$bundle"
  sleep 10
  xcrun simctl io "$device" screenshot "shots/$name.png"
  xcrun simctl spawn "$device" log show --last 2m --style compact --predicate 'process == "AtlanRuntime"' 2>/dev/null \
    | grep -i -A25 "simultaneously\|ambiguous\|UIViewAlertForUnsatisfiableConstraints\|WIDTHDEBUG" | tail -60 || true
  xcrun simctl terminate "$device" "$bundle" || true
}
for device in "$phone" "$pad"; do
  [ -n "$device" ] || continue
  xcrun simctl boot "$device" || true
  xcrun simctl bootstatus "$device" -b
done
# shoot "$phone" phone-landscape-light UIInterfaceOrientationLandscapeRight light "$with_notes"
# shoot "$phone" phone-landscape-dark UIInterfaceOrientationLandscapeRight dark "$with_notes"
# shoot "$phone" phone-landscape-nonotes UIInterfaceOrientationLandscapeRight light "$no_notes"
shoot "$phone" phone-portrait-light UIInterfaceOrientationPortrait light "$with_notes"
shoot "$phone" phone-portrait-welcome UIInterfaceOrientationPortrait light '{}'
if [ -n "$pad" ]; then
  # shoot "$pad" pad-landscape-light UIInterfaceOrientationLandscapeRight light "$with_notes"
  shoot "$pad" pad-portrait-dark UIInterfaceOrientationPortrait dark "$with_notes"
fi
ls -la shots
# The artifact store cannot be reached from the work session: the pictures also go into the log, small.
for shot in shots/*.png; do
  name=$(basename "$shot" .png)
  sips -s format jpeg -s formatOptions 60 -Z 1500 "$shot" --out "/tmp/$name.jpg" >/dev/null
  echo "SHOT-BEGIN $name"
  base64 -i "/tmp/$name.jpg" | fold -w 120
  echo "SHOT-END $name"
done
