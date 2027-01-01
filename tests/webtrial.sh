#!/bin/sh
# One page on screen, under tests/headless.sh: TRIAL is the program, LOGS the folder for the picture.
dir=$(mktemp -d)
cat > "$dir/a.html" <<'H'
<!doctype html><meta charset=utf-8><title>Trial</title><body style="margin:0;background:#b0101c;color:#fff;font:24px sans-serif">
<input id=i style="position:absolute;left:20px;top:20px;width:300px;height:40px" oninput="document.title='typed '+this.value">
<p style="margin:90px 20px">Hello مرحبا 你好</p><div id=d style="width:50px;height:50px;background:#00f"></div>
<script>let x=0;setInterval(()=>{x=(x+5)%500;d.style.marginLeft=x+'px'},16)</script>
H
"$TRIAL" "file://$dir/a.html" 8 > "$LOGS/webtrial.txt" 2>&1 & p=$!
sleep 7; grim "$LOGS/webtrial.png"; wait $p; cat "$LOGS/webtrial.txt"
grep -q 'typed hi' "$LOGS/webtrial.txt"
