#!/bin/sh
# GooberEngine tests: every cart compiles, boots headless, and errors reach the shell.
cd "$(dirname "$0")/.." || exit 1
GE=${GE:-./gooberengine}
mkdir -p build && export GOOBERENGINE_SETTINGS=$PWD/build/settings.txt && rm -f "$GOOBERENGINE_SETTINGS"   # never the user's own
export GOOBERENGINE_CACHE=$PWD/build/cartcache.txt && rm -f "$GOOBERENGINE_CACHE"          # the zipped carts' stub cache
export TMPDIR=$PWD/build/tmp && rm -rf "$TMPDIR" && mkdir -p "$TMPDIR"    # scratch folders: only this run's (the leftover checks look here)
pass=0; fail=0
ok()  { pass=$((pass + 1)); }
bad() { fail=$((fail + 1)); echo "FAIL: $1"; [ -n "$2" ] && printf '%s\n' "$2" | head -20; }

for c in carts/*/ carts/*/*/; do
    [ -f "$c/main.gb" ] || continue      # carts/examples/ is a folder of carts, carts/x/tiles/ is not a cart
    out=$($GE --check "$c" 2>&1) && ok || bad "$c does not compile" "$out"
    out=$($GE --headless --frames 30 "$c" 2>&1) && ! printf '%s' "$out" | grep -q error && ok || bad "$c fails to run" "$out"
done

expect() {  # expect <name> <args> <text the shell must print>
    out=$(eval "$GE --headless --frames 30 $2" 2>&1)
    printf '%s' "$out" | grep -qF -- "$3" && ok || bad "$1: wanted '$3'" "$out"
}
expect "compile error"  tests/carts/compile_error "main.gb:3: error:"
expect "runtime error"  tests/carts/runtime_error "main.gb:4: runtime error:"
expect "call trace"     tests/carts/runtime_error "called from boom"
expect "shell survives" "--exec help tests/carts/compile_error" "RUN [name]"
expect "draw once"      tests/carts/draw_once "map 7 -1"
expect "tile pixels"    tests/carts/draw_once "tile 170 -1"
expect "pixel read"     tests/carts/draw_once "pixel 0 7"
expect "map_pixel"      tests/carts/draw_once "map pixels 170 85 -1 -1 -1"
expect "map_pal reads 3-character cells" tests/carts/map_pal "cells 0/2 0/15 5/10 -1 -1"
expect "map cells count up from pal()"   tests/carts/map_pal "drawn 5 2 13 after 3"
expect "map_plot keeps or sets the palette" tests/carts/map_pal "plotted 5/2 4 1 -1"
expect "pal(-1) map keeps the pixels' own" tests/carts/map_pal "keep 9"
expect "tile_ex scales and flips" tests/carts/tile_ex "tile_ex 1111"
expect "bright darkens and lightens tiles" tests/carts/bright "bright 0,85,170,255,100 0,43,85,128,100 128,170,213,255,100 0,0,0,0,100 255,255,255,255,100 0,43,85,128,100 0,85,170,255,100"
stops() {  # stops <name> <args>: the spin cart ran and never got past its loop (the run itself returning is the stop)
    out=$(eval "$GE --headless --frames 30 $2" 2>&1)
    printf '%s' "$out" | grep -q '^spinning$' && ! printf '%s' "$out" | grep -q '^never$' && ok || bad "$1" "$out"
}
stops "esc stops a loop with no flip" "--type '{esc}' tests/carts/spin"
expect "esc leaves the shell running" "--type '{esc}help{enter}' tests/carts/spin" "RUN [name]"   # --frames quits instead
stops "--frames ends a loop with no flip" tests/carts/spin
out=$($GE --headless --frames 30 --type '{ctrl+r}{ctrl+r}{esc}' tests/carts/spin 2>&1)
[ "$(printf '%s\n' "$out" | grep -c '^spinning$')" = 3 ] && ok || bad "ctrl+r restarts a cart" "$out"
MOUSE="--type '{mouse:10,10}{mouse:15,7}{click:15,7}{rclick:15,7}{mclick:15,7}{wheel:-2}{wheel:3}' tests/carts/mouse"
expect "mouse_dx/dy"    "$MOUSE" "m 000 w 0 d 5,-3"
expect "mouse_btn left"   "$MOUSE" "m 100 "
expect "mouse_btn right"  "$MOUSE" "m 010 "
expect "mouse_btn middle" "$MOUSE" "m 001 "
expect "mouse_hide / mouse_show" tests/carts/mousehide "mouse hide ok"
expect "mouse_move sets"      tests/carts/mousemove "at 30,40"
expect "mouse_move: jump is not movement" tests/carts/mousemove "d 0,0"
expect "mouse_move() centers" tests/carts/mousemove "center 200,120"
expect "mouse_move clamps"    tests/carts/mousemove "clamped 0,239"
expect "wheel down is +"  "$MOUSE" "w 2 d"
expect "wheel up is -"    "$MOUSE" "w -3 d"
# networking: a host cart and a client cart, in two engines on this machine, over TCP then UDP
$GE --headless --frames 30 tests/carts/net_host > build/net_host.out 2>&1 &
net_pid=$!
sleep 0.3
net_out=$($GE --headless --frames 30 tests/carts/net_join 2>&1)
wait $net_pid
net_out="$net_out
$(cat build/net_host.out)"
for want in "net host 1: slot1 777 'hi from 1' from 1" "net host 2: slot1 777 'hi from 1' from 1" \
            "net client 1: id 1 slot0 -5000000000 players 2" "net client 2: id 1 slot0 -5000000000 players 2"; do
    printf '%s' "$net_out" | grep -qF -- "$want" && ok || bad "network: wanted '$want'" "$net_out"
done
expect "missing cart"   "--exec \"load nope\"" "no cart 'nope'"
expect "dir"            "--exec dir" "hello"
expect "dir folders"    "--exec dir" "examples/"
expect "cd"             "--exec \"cd examples\" --exec dir" "rotate"
expect "cd load"        "--exec \"cd examples\" --exec \"load cube\"" "loaded Spinning Cube"
expect "cd .."          "--exec \"cd examples\" --exec \"cd ..\"" "in carts/"
expect "cd top"         "--exec \"cd ..\"" "already at the top"
expect "cd into a cart" "--exec \"cd examples/depth\"" "'depth' is a cart"
expect "cd nowhere"     "--exec \"cd nope\"" "no folder 'nope'"

# ---- RM and the browser's D: deleting a folder here, after Y; in a carts folder of its own ----
rmc=$PWD/build/rmtest
rm_reset() { rm -rf "$rmc" && mkdir -p "$rmc/grp/sub" && cp -r tests/carts/spin "$rmc/a" && cp -r tests/carts/spin "$rmc/b" && touch "$rmc/grp/sub/f" "$rmc/notes.txt"; }
rm_reset
RGE="GOOBERENGINE_CARTS=$rmc $GE"
# GE=x before a function (or eval) is not undone after it in every sh (dash keeps it),
# so set it and put it back by hand
rexpect() { _ge=$GE; GE=$RGE; expect "$@"; GE=$_ge; }
rexpect "rm asks"         "--exec \"rm a\"" "delete a and everything in it?"
rexpect "rm n keeps"      "--exec \"rm a\" --exec n" "not deleted"
[ -d "$rmc/a" ] && ok || bad "rm n: a is gone"
rexpect "rm y deletes"    "--exec \"rm grp\" --exec y" "deleted grp"
[ ! -e "$rmc/grp" ] && ok || bad "rm y: grp is still there"
rexpect "rm a path"       "--exec \"rm ../a\"" "not a path"
rexpect "rm a file"       "--exec \"rm notes.txt\"" "not a folder or a zipped cart"
rexpect "rm nowhere"      "--exec \"rm nope\"" "no folder 'nope'"
rexpect "rm loaded cart"  "--exec \"load a\" --exec \"rm a\"" "is the loaded cart"
eval "$RGE --headless --frames 10 --exec browse --type 'dn'" >/dev/null 2>&1
[ -d "$rmc/a" ] && ok || bad "browse D N: a is gone"
rexpect "browse D Y"      "--exec browse --type 'dy'" "deleted a"
[ ! -e "$rmc/a" ] && [ -d "$rmc/b" ] && ok || bad "browse D Y: deleted the wrong thing"
rm -rf "$rmc"

# ---- SAVE other on a named cart (save as), and RENAME ----
rn_reset() { rm -rf "$rmc" && mkdir -p "$rmc" && cp -r tests/carts/spin "$rmc/a" && cp -r tests/carts/spin "$rmc/b"; }
rn_reset
rexpect "save as"           "--exec \"load a\" --exec \"save c\" --exec info" "saved as rmtest/c"
[ -f "$rmc/c/main.gb" ] && [ -f "$rmc/a/main.gb" ] && ok || bad "save as: a and c are not both there"
grep -qx 'title = c' "$rmc/c/header.txt" && ok || bad "save as: the title didn't follow the name" "$(cat "$rmc/c/header.txt" 2>&1)"
rexpect "save as taken"     "--exec \"load a\" --exec \"save b\"" "overwrite it? (Y/N)"
rexpect "save as same name" "--exec \"load a\" --exec \"save a\"" "nothing to save"
rexpect "save as bad name"  "--exec \"load a\" --exec \"save x/y\"" "letters, digits"
out=$(GOOBERENGINE_CARTS=$rmc $GE --headless --frames 400 --exec "load a" --exec edit --type '{ctrl+end}{enter}print(42){esc}save d{enter}' 2>&1)
grep -qxF 'print(42)' "$rmc/d/main.gb" && ! grep -qxF 'print(42)' "$rmc/a/main.gb" && ok || bad "save as: the edits went to the wrong cart" "$out"
rn_reset
rexpect "rename"            "--exec \"load a\" --exec \"rename z\" --exec info" "renamed a to z"
[ -f "$rmc/z/main.gb" ] && [ ! -e "$rmc/a" ] && ok || bad "rename: a wasn't moved to z"
rexpect "rename taken"      "--exec \"load z\" --exec \"rename b\"" "'b' already exists"
rexpect "rename same"       "--exec \"load z\" --exec \"rename z\"" "already named z"
rexpect "rename usage"      "--exec rename" "usage: RENAME name"
out=$(GOOBERENGINE_CARTS=$rmc $GE --headless --frames 400 --exec "load b" --exec edit --type '{ctrl+end}{enter}print(7){esc}rename e{enter}y{enter}' 2>&1)
printf '%s' "$out" | grep -qF 'save changes? (Y/N)' && grep -qxF 'print(7)' "$rmc/e/main.gb" && [ ! -e "$rmc/b" ] && ok || bad "rename y: saved and renamed" "$out"
out=$(GOOBERENGINE_CARTS=$rmc $GE --headless --frames 400 --exec "load e" --exec edit --type '{ctrl+end}{enter}print(8){esc}rename f{enter}cls{enter}' 2>&1)
[ -d "$rmc/e" ] && [ ! -e "$rmc/f" ] && ok || bad "rename then another command: renamed anyway" "$out"
rexpect "rename untitled"   "--exec \"rename g\"" "saved as rmtest/g"
rm -rf "$rmc"

# ---- Tab in the console: completes commands, and the names a command takes ----
rm -rf "$rmc" && mkdir -p "$rmc/grp" && for c in apple apricot grp/inner; do cp -r tests/carts/spin "$rmc/$c"; done
rexpect "tab: a command"       "--type 'rena{tab}{enter}'" "usage: RENAME name"
rexpect "tab: one cart"        "--type 'load apr{tab}{enter}'" "loaded apricot"
rexpect "tab: lists them"      "--type 'load ap{tab}'" "apple  apricot"
rexpect "tab: into a folder"   "--type 'load g{tab}i{tab}{enter}'" "loaded inner"
rexpect "tab: cd"              "--type 'cd {tab}{enter}'" "in grp/"
rexpect "tab: mid-line"        "--type 'lo apricot{left}{left}{left}{left}{left}{left}{left}{left}{tab}{enter}'" "loaded apricot"
rm -rf "$rmc"

# ---- THEME: the editors' colors, kept in settings.txt ----
expect "theme list"     "--exec theme" "theme: blue  (blue green orange grey)"
expect "theme set"      "--exec \"theme green\"" "theme: green"
grep -qxF 'theme = green' "$GOOBERENGINE_SETTINGS" && ok || bad "theme kept in settings.txt" "$(cat "$GOOBERENGINE_SETTINGS" 2>&1)"
expect "theme remembered" "--exec theme" "theme: green  ("
expect "theme white = grey" "--exec \"theme white\"" "theme: grey"
expect "theme unknown"  "--exec \"theme pink\"" "no theme 'pink'"
rm -f "$GOOBERENGINE_SETTINGS"


# ---- slots, the dot limit, the old file formats ----
expect "slot 0"         tests/carts/slots "a 119 7 40x24"
expect "load a slot"    tests/carts/slots "b -1 0"
expect "swap a slot"    tests/carts/slots "c 60 -1 1"
expect "map slot size"  tests/carts/slots "d 937 -1 80x24"
expect "free a slot"    tests/carts/slots "e -1 0"
expect "tile 0 is a tile" tests/carts/slots "f 0 -1"
expect "palette slots"  tests/carts/slots "g 21 6 2"
expect "palette slot 0" tests/carts/slots "h 21"
expect "empty slot"     tests/carts/slots "swap_map: slot 7 is empty"
expect "dot limit"      tests/carts/dots "limit 300000"
expect "cls is free"    tests/carts/dots "cls 0"
expect "over the limit" tests/carts/dots "full 100000 255 170"
expect "flip resets"    tests/carts/dots "flip 0"
expect "clip counts"    tests/carts/dots "clip 100"
expect "cls ignores limit" tests/carts/dots "cls free 0 85"
expect "dot_limit(n)"   tests/carts/dots "small 5 255 85"
expect "rect_fill_fast" tests/carts/dots "fast 0 85 170 170 85"
expect "dot is plot"    tests/carts/dots "dot 2 255"
expect "palette argument: each command" tests/carts/call_pal "each 4 5 255 6 7 8 9 10 11"
expect "palette argument: text, print" tests/carts/call_pal "text 1 1"
expect "palette argument: cls, -1, pal() kept" tests/carts/call_pal "after 14 170 0 3 85 3"
expect "palette argument: range" tests/carts/call_pal "plot: palettes are 0-15, got 16"
expect "dot_limit range" tests/carts/dots "dot_limit: -1 out of range 0-1000000"
expect "bad .g64"       tests/carts/badg64 "tileset.g64: a 10 x 10 tileset has 100 pixels (100 characters), this one has 3 characters"
LC=$PWD/build/lcarts; rm -rf "$LC" && mkdir -p "$LC" && cp -r tests/carts/legacy "$LC/"
out=$(GOOBERENGINE_CARTS=$LC $GE --headless --frames 10 legacy 2>&1); said() { printf '%s' "$out" | grep -qF -- "$2" && ok || bad "$1: wanted '$2'" "$out"; }
said "old formats read" 't 76 m -1 5 160x96'
out=$(GOOBERENGINE_CARTS=$LC $GE --headless --frames 10 --exec "load legacy" --exec save --exec run 2>&1)
said "old formats saved" 'saved tiles/tileset.g64, maps/map.g64, sfx/sfx.g64, music/music.g64'
said "converted cart runs the same" 't 76 m -1 5 160x96'
[ -f "$LC/legacy/tiles.txt.old" ] && [ ! -f "$LC/legacy/tiles.txt" ] && [ -f "$LC/legacy/maps/map.g64" ] && ok || bad "old files become *.old" "$(ls -R "$LC/legacy")"
[ "$(head -1 "$LC/legacy/maps/map.g64")" = 33 ] && ok || bad "an old map is 4 x 4 screens" "$(head -1 "$LC/legacy/maps/map.g64")"
# sound and music that are still text in their folders (sfx/sfx.txt ...): oldsound has seedling's, as they were
cp -r tests/carts/oldsound "$LC/"
out=$(GOOBERENGINE_CARTS=$LC $GE --headless --frames 10 oldsound 2>&1);  said "old sound text read" 'oldsound 1'
out=$(GOOBERENGINE_CARTS=$LC $GE --headless --frames 10 --exec "load oldsound" --exec save 2>&1)
said "old sound text saved" 'saved sfx/sfx.g64, music/music.g64'
# what seedling's sound and music were when oldsound was made (seedling itself keeps changing)
OE=tests/carts/oldsound-expected
cmp -s $OE/sfx.g64 "$LC/oldsound/sfx/sfx.g64" && ok || bad "old sfx.txt converts exactly" "$(diff $OE/sfx.g64 "$LC/oldsound/sfx/sfx.g64" | head)"
cmp -s $OE/music.g64 "$LC/oldsound/music/music.g64" && ok || bad "old music.txt converts exactly" "$(diff $OE/music.g64 "$LC/oldsound/music/music.g64" | head)"
[ -f "$LC/oldsound/sfx/sfx.txt.old" ] && [ ! -f "$LC/oldsound/sfx/sfx.txt" ] && ok || bad "old sfx.txt becomes sfx.txt.old" "$(ls -R "$LC/oldsound")"

# ---- the header: TITLE / AUTHOR / VERSION and the header screen rewrite only their lines ----
cp -r tests/carts/spin "$LC/hdr" && printf '# notes\ntitle = Spin Test\nslot tiles 0 = tileset\n' > "$LC/hdr/header.txt"
out=$(GOOBERENGINE_CARTS=$LC $GE --headless --frames 10 --exec "load hdr" --exec "title cave game" --exec "version 2" --exec 'author ""' --exec info 2>&1)
said "TITLE sets the title" 'title   cave game'
printf '# notes\ntitle = cave game\nversion = 2\nauthor =\nslot tiles 0 = tileset\n' | cmp -s - "$LC/hdr/header.txt" && ok || bad "TITLE keeps the other lines, new ones before the slots" "$(cat "$LC/hdr/header.txt")"
out=$(GOOBERENGINE_CARTS=$LC $GE --headless --frames 10 --exec "load hdr" --exec 'title ""' 2>&1);  said 'TITLE "" is the folder name' 'title: hdr'
out=$(GOOBERENGINE_CARTS=$LC $GE --headless --frames 80 --exec "load hdr" --exec header --type 'abc{down}me{esc}info{enter}' 2>&1)
said "the header screen writes as you type" 'title   abc'
said "the header screen moves between fields" 'author  me'

# ---- the code editor, driven by scripted keys in a scratch carts folder ----
TC=$PWD/build/tcarts
edit() {    # edit <name> <keys>: NEW cart "t", type the keys; leaves output in $out, code in $TC/t/main.gb
    rm -rf "$TC" && mkdir -p "$TC"
    out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 400 --exec "new t" --type "$2" 2>&1)
}
has()  { grep -qxF -- "$2" "$TC/t/main.gb" && ok || bad "$1: main.gb has no line '$2'" "$(cat "$TC/t/main.gb")"; }
hasnt() { [ -f "$TC/t/main.gb" ] || { bad "$1: no main.gb"; return; }; grep -qF -- "$2" "$TC/t/main.gb" && bad "$1: main.gb still has '$2'" "$(cat "$TC/t/main.gb")" || ok; }
said() { printf '%s' "$out" | grep -qF -- "$2" && ok || bad "$1: wanted '$2'" "$out"; }
# Switching editors: NEW lands in the code editor, LOAD in the shell. From the shell, the commands
# (tiles{enter} ...). In an editor, a click on its icon at y 5 (the icons are 10 px apart, from
# x 10): code 15, tiles 25, map 35, sound 45, music 55, font 65. While the file tree (F8) is
# shown they start at its edge, x 72: code 77, tiles 87, map 97, sound 107, music 117, font 127.
# The shell's icon is at the right, before the cart browser's and save: x 334.
edit "shell icon" '{click:334,5}edit{enter}{ctrl+end}{enter}zz{ctrl+s}'; has "shell icon: back in the editor" 'zz'; hasnt "shell icon: typed in the shell" 'edit'
# shell, browse, save, save all, run, fullscreen and quit sit at the right end of the bar: x 334, 344, 354, 364, 374, 384, 394 (the screen is 400 wide)
edit "browse icon" '{click:344,5}{esc}{ctrl+end}{enter}bb{ctrl+s}'; has "browse icon: Esc comes back to the editor" 'bb'
edit "browse icon picks" '{click:344,5}{enter}'; said "browse icon: Enter runs the cart" '> run t'
edit "save icon" '{ctrl+end}{enter}s1{click:354,5}{esc}';  has "save icon: saves the code" 's1'
edit "save all icon" '{ctrl+end}{enter}s2{click:364,5}{esc}'; has "save all icon: saves the code" 's2'; said "save all icon: says so" '[top] saved all'
edit "ctrl+shift+s" '{ctrl+end}{enter}s3{ctrl+shift+s}{esc}'; has "ctrl+shift+s: saves the code" 's3'
edit "save all, nothing to save" '{ctrl+s}{ctrl+shift+s}'; said "save all, nothing to save" '[top] nothing to save'

edit "type, save"   '{ctrl+end}{enter}print("added"){ctrl+s}';          has "type, save" 'print("added")'
edit "auto indent"  '{ctrl+end}{enter}if 1{enter}x = 1{ctrl+s}';         has "auto indent" '  x = 1'
# a whole block on one line (line ends are only spaces) opens nothing, even before a comment
edit "one-line block: no indent" "{ctrl+end}{enter}for local i:int = 1 to 3 print(i) next 'x{enter}if 1 x = 1 endif{enter}y = 1{ctrl+s}"
has "one-line block: no indent" 'if 1 x = 1 endif'; has "one-line block: no indent 2" 'y = 1'
edit "undo"         '{ctrl+end}{enter}abc{ctrl+z}{ctrl+s}';             hasnt "undo" 'abc'
edit "redo"         '{ctrl+end}{enter}abc{ctrl+z}{ctrl+y}{ctrl+s}';     has "redo" 'abc'
edit "copy line"    '{ctrl+home}{ctrl+c}{ctrl+end}{enter}{ctrl+v}{ctrl+s}'
n=$(grep -c "^' t - a new" "$TC/t/main.gb"); [ "$n" = 2 ] && ok || bad "copy line: wanted 2 copies, got $n"
edit "find"         '{ctrl+f}SHADE_2{enter}SHADE_1{ctrl+s}';            has "find" '  circle_fill(x, y, 8, shade_1)'
# the console keeps case out: what is typed into it becomes lowercase (what's already in a file stays)
edit "typed lowercase" '{ctrl+end}{enter}PRINT("Hi There"){ctrl+s}';      has "typed lowercase" 'print("hi there")'
has "typed lowercase: the rest kept" 'local x:fixed = SCREEN_W / 2, y:fixed = SCREEN_H / 2'
out=$($GE --headless --frames 30 --type 'ZZQQ{enter}' 2>&1); said "shell: typed lowercase" "unknown command 'zzqq'"
edit "comment"      '{ctrl+g}2{enter}{ctrl+/}{ctrl+s}';                  has "comment" "' strict"
edit "select"       '{ctrl+home}{shift+down}{shift+down}{del}{ctrl+s}'; hasnt "select" 'strict'
edit "unindent"     '{ctrl+g}7{enter}{shift+tab}{ctrl+s}';              has "unindent" 'if btn(BTN_LEFT) then x :- 2 endif'
edit "error line"   '{ctrl+g}3{enter}local a:int[2] : a[5] = 1{ctrl+r}'; said "error line" '[editor] line 3: Array index 5'
edit "run, esc"     '{ctrl+r}{esc}{ctrl+end}{enter}zzz{ctrl+s}';         has "run, esc" 'zzz'
edit "unsaved"      '{ctrl+end}{enter}q{esc}new t2{enter}';              said "unsaved" 'unsaved changes'
edit "discard"      '{ctrl+end}{enter}q{esc}new t2{enter}y';            said "discard" 'created'
edit "keep"         '{ctrl+end}{enter}q{esc}new t2{enter}n';            said "keep" 'kept your changes'
edit "keep (esc)"   '{ctrl+end}{enter}q{esc}new t2{enter}{esc}';        said "keep (esc)" 'kept your changes'

# ---- the settings screen (F10, SETTINGS, or the tree's bottom-left button): lines are theme,
# volume, music, sound fx, fullscreen, window size; Left / Right change the one picked ----
ST=$GOOBERENGINE_SETTINGS
sethas() { grep -qxF -- "$2" "$ST" 2>/dev/null && ok || bad "$1: settings.txt has no line '$2'" "$(cat "$ST" 2>&1)"; }
out=$($GE --headless --frames 30 --exec settings --type '{down}{left}{left}' 2>&1); said "settings: volume" '[settings] volume: 8'
sethas "settings kept" 'volume = 8'; sethas "settings: the rest written too" 'music_volume = 10'
out=$($GE --headless --frames 30 --exec settings --type '{right}' 2>&1); sethas "settings: theme" 'theme = green'
sethas "settings: the volume stays" 'volume = 8'
out=$($GE --headless --frames 30 --exec settings --type '{down}{down}{down}{down}{down}{right}' 2>&1); sethas "settings: window size" 'scale = 4'
out=$($GE --headless --frames 30 --exec settings --type '{down}{down}{down}{down}{enter}' 2>&1); sethas "settings: fullscreen" 'fullscreen = yes'
# the volume bar: step i is at x 72 + 86 + 8i (beside the file tree), y 50
out=$($GE --headless --frames 30 --exec settings --type '{click:186,50}' 2>&1); sethas "settings: click the volume bar" 'volume = 4'
out=$($GE --headless --frames 30 --exec "theme orange" 2>&1); sethas "THEME keeps the other settings" 'volume = 4'
printf 'mine = kept\n' >> "$ST"; $GE --headless --frames 30 --exec settings --type '{right}' > /dev/null 2>&1
sethas "settings.txt keeps lines it doesn't know" 'mine = kept'
out=$($GE --headless --frames 60 --type '{f10}{esc}help{enter}' 2>&1); said "F10, Esc: back to the shell" 'RUN [name]'
rm -f "$ST"
out=$($GE --headless --frames 40 --exec "load examples/seedling" --type 'edit{enter}{click:30,235}{down}{left}' 2>&1); said "the tree's settings button" '[settings] volume: 9'
edit "settings: Esc goes back" '{click:77,5}{f10}{esc}{ctrl+end}{enter}zzz{ctrl+s}'; has "settings: Esc goes back" 'zzz'
# ---- help (F1): every keyword, type, command and constant has a page; F1 opens the one under the cursor
out=$($GE --help-check 2>&1) && ok || bad "help: a page for everything" "$out"
edit "help: F1 on a command"  '{ctrl+end}{enter}rect_fill{f1}';      said "help: F1 on a command" '[help] rect, rect_fill'
edit "help: F1 inside a word" '{ctrl+end}{enter}eachin{left}{left}{f1}'; said "help: F1 inside a word" '[help] for ... eachin'
edit "help: F1 on a keyword"  '{ctrl+end}{enter}endif{f1}';          said "help: F1 on a keyword" '[help] if'
edit "help: F1 on a constant" '{ctrl+end}{enter}KEY_SPACE{f1}';      said "help: F1 on a constant" '[help] key_down, key_hit'
edit "help: F1 on a suffix"   '{ctrl+end}{enter}x = left$(a$, 2){left}{left}{left}{left}{left}{left}{left}{left}{f1}'
said "help: F1 on a suffix" '[help] String functions'
edit "help: F1 on a number"   '{ctrl+end}{enter}x = 42{f1}';         said "help: F1 on a number" '[help] Numbers'
edit "help: F1 on a comment"  "{ctrl+end}{enter}' hello{f1}";        said "help: F1 on a comment" '[help] Comments'
edit "help: F1 on own name"   '{ctrl+end}{enter}zzqqx{f1}';          said "help: F1 on own name" "no page for 'zzqqx'"
edit "help: Esc back to the code" '{ctrl+end}{enter}cls{f1}{esc}(){esc}edit{enter}{f1}{esc}x{ctrl+s}'; has "help: Esc back to the code" 'cls()x'
edit "help: F1 in the help is the index" '{ctrl+end}{enter}cls{f1}{f1}';  said "help: F1 in the help is the index" '[help] Index: '
edit "help: F1 twice, back to the page" '{ctrl+end}{enter}cls{f1}{f1}{f1}{esc}y{ctrl+s}'; has "help: F1 twice, back to the page" 'clsy'
edit "help: narrow the index" '{ctrl+end}{enter}cls{f1}{f1}tile{enter}'; said "help: narrow the index" '[help] tile'
out=$($GE --headless --frames 30 --exec "help index" 2>&1); said "help: HELP index" '[help] Index: '
# the top bar's buttons: back (x 1-43), forward (45-105), contents (268-322), index (324-360), close (362-398)
went() {    # went <name> <places, | after each>: where the help went, in order
    got=$(printf '%s\n' "$out" | grep '^\[help\]' | sed 's/^\[help\] //; s/: [0-9]* names.*//' | tr '\n' '|')
    [ "$got" = "$2" ] && ok || bad "$1: went $got, wanted $2"
}
out=$($GE --headless --frames 40 --exec "help cls" --type '{tab}{enter}{click:10,5}' 2>&1)
went "help: the back button" 'cls|clip|cls|'
out=$($GE --headless --frames 40 --exec "help cls" --type '{tab}{enter}{click:10,5}{click:60,5}' 2>&1)
went "help: the forward button" 'cls|clip|cls|clip|'
out=$($GE --headless --frames 50 --exec "help cls" --type '{click:340,5}{enter}{click:10,5}{click:10,5}{click:60,5}{click:60,5}' 2>&1)
went "help: the index is a place to go back to" 'cls|Index|abs, sgn, min, max|Index|cls|Index|abs, sgn, min, max|'
out=$($GE --headless --frames 40 --exec "help cls" --type '{click:300,5}{alt+left}{alt+right}' 2>&1)
went "help: contents button, Alt+arrows" 'cls|Contents|cls|Contents|'
out=$($GE --headless --frames 40 --exec "help cls" --type '{tab}{enter}x{esc}{click:10,5}' 2>&1)
went "help: typing goes to the index, back returns" 'cls|clip|clip|cls|'
edit "help: the close button" '{ctrl+end}{enter}cls{f1}{tab}{enter}{click:380,5}y{ctrl+s}'; has "help: the close button" 'clsy'
edit "help: back from the first place leaves" '{ctrl+end}{enter}cls{f1}{click:10,5}y{ctrl+s}'; has "help: back from the first place leaves" 'clsy'
edit "help: follow a link"    '{ctrl+end}{enter}cls{f1}{tab}{enter}'; said "help: follow a link" '[help] clip'
edit "help: back"             '{ctrl+end}{enter}cls{f1}{tab}{enter}{alt+left}{alt+left}y{ctrl+s}'; has "help: back" 'clsy'
edit "help: search"           '{ctrl+end}{enter}{f1}circle_f{enter}'; said "help: search" '[help] circle, circle_fill'
out=$($GE --headless --frames 30 --type '{f1}' 2>&1);     said "help: F1 in the shell is the index" '[help] Index: 409 names'
out=$($GE --headless --frames 30 --type 'load{f1}' 2>&1); said "help: F1 in the shell narrows to the command" 'first LOAD (shell)'
out=$($GE --headless --frames 30 --type 'load{f1}{enter}' 2>&1); said "help: F1 in the shell, Enter" '[help] LOAD'
out=$($GE --headless --frames 30 --type '{f1}{esc}cls{enter}help{enter}' 2>&1); said "help: Esc from the index, back to the prompt" 'RUN [name]'
out=$($GE --headless --frames 30 --type '{f1}{f1}help{enter}' 2>&1);    said "help: F1 twice, back to the prompt" 'RUN [name]'
out=$($GE --headless --frames 30 --type 'zzqqx{f1}' 2>&1); said "help: F1 in the shell, unknown" "no page names with 'zzqqx'"
out=$($GE --headless --frames 30 --exec "help music" 2>&1); said "help: HELP word" '[help] music'
out=$($GE --headless --frames 30 --exec "help zzqqx" 2>&1); said "help: HELP unknown" "no help for 'zzqqx'"
out=$($GE --headless --frames 40 --exec "load examples/seedling" --type 'tiles{enter}{f1}' 2>&1); said "help: F1 in the tile editor" '[help] Tile editor'

# the indent line (the 7th, fourth from the bottom): smart, auto, none
out=$($GE --headless --frames 30 --exec settings --type '{up}{up}{up}{up}{up}{up}{right}' 2>&1); said "settings: indent" '[settings] indent: auto'
sethas "settings: indent kept" 'indent = auto'
# the right click line (second from the bottom): the tile editor's right button, eyedrop at first
sethas "settings: right click is eyedrop at first" 'tile_right = eyedrop'
out=$($GE --headless --frames 30 --exec settings --type '{up}{up}{up}{right}' 2>&1); said "settings: right click" '[settings] right click: color B'
sethas "settings: right click kept" 'tile_right = color_b'
# the code font line (fourth from the bottom): tiny, small, normal (at first), large, huge
sethas "settings: code font is normal at first" 'code_font = normal'
out=$($GE --headless --frames 30 --exec settings --type '{up}{up}{up}{up}{up}{right}' 2>&1); said "settings: code font" '[settings] code font: large'
sethas "settings: code font kept" 'code_font = large'
# the ui font line (third from the bottom): normal (at first), bold; games keep the built-in font
sethas "settings: ui font is normal at first" 'ui_font = normal'
out=$($GE --headless --frames 30 --exec settings --type '{up}{up}{up}{up}{right}' 2>&1); said "settings: ui font" '[settings] ui font: bold'
sethas "settings: ui font kept" 'ui_font = bold'
out=$($GE --headless --frames 30 --exec settings --type '{up}{up}{up}{up}{right}' 2>&1); sethas "settings: ui font wraps" 'ui_font = normal'
sethas "settings: stop to console is on at first" 'stop_to_console = yes'
out=$($GE --headless --frames 30 --exec settings --type '{up}{up}{enter}' 2>&1); said "settings: stop to console" '[settings] stop to console: off'
sethas "settings: stop to console kept" 'stop_to_console = no'
# off: a run from an editor comes back to it, and so does RUN from the shell (to the code editor)
edit "stop to editor" '{ctrl+r}{esc}{ctrl+end}{enter}zzz{ctrl+s}';                     has "stop to editor: back in the editor" 'zzz'
edit "stop to editor, font" '{click:127,5}{f8}a{del}{ctrl+r}{esc}help{enter}'
printf '%s' "$out" | grep -qF 'RUN [name]' && bad "stop to editor, font: landed in the console" "$out" || ok
edit "stop to editor, shell" '{esc}run{enter}{esc}{ctrl+end}{enter}yyy{ctrl+s}';         has "stop to editor, shell RUN" 'yyy'
$GE --headless --frames 30 --exec settings --type '{up}{up}{enter}' > /dev/null 2>&1; sethas "settings: stop to console back on" 'stop_to_console = yes'
cp "$ST" build/settings.bak
for f in normal bold; do
    printf 'ui_font = %s\n' $f > "$ST"
    $GE --headless --frames 5 --shot build/ui-$f.png > /dev/null 2>&1                  # the shell
    $GE --headless --frames 5 --shot build/game-$f.png carts/hello > /dev/null 2>&1    # a game's text
done
cmp -s build/ui-normal.png build/ui-bold.png && bad "ui font: bold changes the shell" "same picture" || ok
cmp -s build/game-normal.png build/game-bold.png && ok || bad "ui font: games keep the built-in font" "pictures differ"
mv build/settings.bak "$ST"
# Ctrl + wheel in the code editor: a size each step, kept in settings.txt; the plain wheel scrolls
edit "ctrl+wheel: smaller" '{mouse:200,100}{down:left ctrl}{wheel:-1}{wheel:-1}{up:left ctrl}'; said "ctrl+wheel: smaller" '[editor] code font: small'
sethas "ctrl+wheel: kept" 'code_font = small'
edit "ctrl+wheel: no smaller than tiny" '{mouse:200,100}{down:left ctrl}{wheel:-1}{wheel:-1}{up:left ctrl}{wheel:-1}'; sethas "ctrl+wheel: tiny" 'code_font = tiny'
edit "ctrl+wheel: larger" '{mouse:200,100}{down:left ctrl}{wheel:1}{wheel:1}{wheel:1}{up:left ctrl}'; said "ctrl+wheel: larger" '[editor] code font: large'
sethas "ctrl+wheel: large kept" 'code_font = large'
edit "large font: typing" '{ctrl+end}{enter}hello = 1{ctrl+s}'; has "large font: typing" 'hello = 1'
edit "ctrl+wheel: no larger than huge" '{mouse:200,100}{down:left ctrl}{wheel:1}{wheel:1}{wheel:1}{up:left ctrl}'; said "ctrl+wheel: huge" '[editor] code font: huge'
sethas "ctrl+wheel: huge kept" 'code_font = huge'
edit "huge font: typing" '{ctrl+end}{enter}hello = 2{ctrl+s}'; has "huge font: typing" 'hello = 2'
edit "auto indent: no block indent" '{ctrl+end}{enter}  if 1{enter}x = 1{ctrl+s}'; has "auto indent: no block indent" '  x = 1'
edit "auto indent: backspace undoes Enter" '{ctrl+end}{enter}  abc{enter}{backspace}d{ctrl+s}'; has "auto indent: backspace undoes Enter" '  abcd'
edit "auto indent: then backspace is one space" '{ctrl+end}{enter}    abc{enter}x{backspace}{backspace}y{ctrl+s}'; has "auto indent: then backspace is one space" '   y'
printf 'indent = smart\n' > "$ST"
# a click leaves an empty selection; Backspace from there (2 spaces at a time) must not turn it
# into a selection past the end of the line, which deleted past the text and broke the lines nearby
edit "backspace after a click" '{ctrl+g}3{enter}        {click:300,35}{backspace}{backspace}{backspace}{backspace}Q{ctrl+s}'
has "backspace after a click" 'strict'; has "backspace after a click: the line" 'q'
has "backspace after a click: the next line" 'local x:fixed = SCREEN_W / 2, y:fixed = SCREEN_H / 2'
printf 'indent = none\n' > "$ST"
edit "no indent" '{ctrl+end}{enter}  if 1{enter}x = 1{ctrl+s}'; has "no indent" 'x = 1'
rm -f "$ST"
# the effects page (the last line): sliders by key, kept in settings.txt, read back and clamped
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{right}{right}' 2>&1); said "effects: crt by steps" '[settings] crt bend: 10%'
sethas "effects: crt kept" 'fx_crt = 10'
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{down}{left}' 2>&1); said "effects: tint wraps" '[settings] tint: 345 deg'
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{down}{down}{shift+left}' 2>&1); said "effects: fine step" '[settings] saturation: 99%'
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{up}{up}{up}{up}{end}' 2>&1); said "effects: burn tops out" '[settings] screen burn: 80%'
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{up}{enter}' 2>&1); said "effects: reset" '[settings] effects: all off'
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{up}{up}{up}{right}{right}' 2>&1); said "effects: bleed by steps" '[settings] bleed: 10%'
sethas "effects: bleed kept" 'fx_bleed = 10'
sethas "effects: reset kept" 'fx_saturation = 100'
printf 'fx_burn = 200\nfx_tint = 400\nfx_bleed = 900\n' > "$ST"
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{up}{up}{up}{up}{left}' 2>&1); said "effects: burn clamped on load" '[settings] screen burn: 75%'
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{down}{shift+right}' 2>&1); said "effects: tint wrapped on load" '[settings] tint: 41 deg'
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{up}{up}{up}{left}' 2>&1); said "effects: bleed clamped on load" '[settings] bleed: 95%'
rm -f "$ST"
# a cart's own effects: header.txt's fx_ lines, over the player's while it runs (and only then)
FX=build/fxcart && rm -rf "$FX" && cp -r tests/carts/spin "$FX"
printf 'title = fx\nfx_crt = 40\nfx_tint = 400\nfx_burn = 200\nfx_bleed = lots\n# fx_saturation = 0\n' > "$FX/header.txt"
printf 'fx_scanlines = 30\nfx_bleed = 20\n' > "$ST"
out=$($GE --headless --frames 10 "$FX" 2>&1)
said "cart fx: the cart's over the player's (clamped, wrapped, bad lines skipped)" '[fx] the cart'"'"'s: crt 40 tint 40 saturation 100 scanlines 30 burn 80 bleed 20'
said "cart fx: the player's when it's over" '[fx] the player'"'"'s again: crt 0 tint 0 saturation 100 scanlines 30 burn 0 bleed 20'
grep -q 'fx_crt\|fx_tint\|fx_burn' "$ST" && bad "cart fx: never written to settings.txt" "$(cat "$ST")" || ok
out=$($GE --headless --frames 30 --exec settings --type '{up}{right}{up}{up}{enter}' 2>&1); said "effects: cart's own toggles" "[settings] cart's own effects: off (yours always)"
sethas "effects: cart's own kept" 'cart_fx = no'
out=$($GE --headless --frames 10 "$FX" 2>&1)
said "cart fx: cart_fx = no keeps the player's" '[fx] the cart'"'"'s, but cart_fx = no: crt 0 tint 0 saturation 100 scanlines 30 burn 0 bleed 20'
printf 'title = plain\n' > "$FX/header.txt"
out=$($GE --headless --frames 10 "$FX" 2>&1)
case "$out" in *"[fx]"*) bad "cart fx: a cart without fx_ lines says nothing" "$out" ;; *) ok ;; esac
rm -f "$ST"
# the header screen's "override": the player's six effects become the cart's, in place of its old fx_ lines
FXC=$PWD/build/fxcarts && rm -rf "$FXC" && mkdir -p "$FXC" && cp -r tests/carts/spin "$FXC/h" && cp -r tests/carts/spin "$FXC/bare"
printf 'title = fx\n# fx_saturation = 0\nfx_crt = 5\nslot tiles 0 = tileset\nfx_bleed = 9\n' > "$FXC/h/header.txt"
printf 'fx_scanlines = 30\nfx_tint = 90\n' > "$ST"
out=$(GOOBERENGINE_CARTS=$FXC $GE --headless --frames 40 --exec "load h" --exec header --type '{click:165,108}' 2>&1)
said "header: override" "[header] effects: yours are the cart's now (crt 0  tint 90  sat 100  scan 30  burn 0  bleed 0)"
printf 'title = fx\n# fx_saturation = 0\nfx_crt = 0\nfx_tint = 90\nfx_saturation = 100\nfx_scanlines = 30\nfx_burn = 0\nfx_bleed = 0\nslot tiles 0 = tileset\n' | cmp -s - "$FXC/h/header.txt" && ok || bad "header: override replaces the fx_ lines where they were" "$(cat "$FXC/h/header.txt")"
out=$(GOOBERENGINE_CARTS=$FXC $GE --headless --frames 40 --exec "load bare" --exec header --type '{click:165,108}' 2>&1)
grep -qxF 'fx_scanlines = 30' "$FXC/bare/header.txt" && grep -qxF 'title = bare' "$FXC/bare/header.txt" && ok || bad "header: override makes a header.txt" "$(cat "$FXC/bare/header.txt" 2>&1)"
out=$(GOOBERENGINE_CARTS=$FXC $GE --headless --frames 40 --exec "load h" --exec 'title cave' 2>&1)
grep -qxF 'fx_tint = 90' "$FXC/h/header.txt" && ok || bad "header: TITLE keeps the fx_ lines" "$(cat "$FXC/h/header.txt")"
# "clear": every fx_ line goes, the rest stays
out=$(GOOBERENGINE_CARTS=$FXC $GE --headless --frames 40 --exec "load h" --exec header --type '{click:212,108}' 2>&1)
said "header: clear" "[header] effects: cleared (the cart runs with the player's own)"
printf 'title = cave\n# fx_saturation = 0\nslot tiles 0 = tileset\n' | cmp -s - "$FXC/h/header.txt" && ok || bad "header: clear takes out only the fx_ lines" "$(cat "$FXC/h/header.txt")"
rm -f "$ST"
if command -v python3 > /dev/null; then      # the levels reach the sound
    printf 'volume = 0\n' > "$ST"; $GE --headless --frames 70 --wav build/quiet.wav tests/carts/tone > /dev/null 2>&1
    got=$(python3 -I tests/wav_check.py build/quiet.wav 0.1 0.45); case "$got" in "peak 0 "*) ok ;; *) bad "volume 0 is silent" "$got" ;; esac
    printf 'sfx_volume = 5\n' > "$ST"; $GE --headless --frames 70 --wav build/half.wav tests/carts/tone > /dev/null 2>&1
    rm -f "$ST"; $GE --headless --frames 70 --wav build/full.wav tests/carts/tone > /dev/null 2>&1
    half=$(python3 -I tests/wav_check.py build/half.wav 0.1 0.45 | cut -d' ' -f2); full=$(python3 -I tests/wav_check.py build/full.wav 0.1 0.45 | cut -d' ' -f2)
    [ $(( half * 2 )) -ge $(( full - 200 )) ] && [ $(( half * 2 )) -le $(( full + 200 )) ] && ok || bad "sfx_volume 5 is half as loud" "half $half full $full"
    printf 'music_volume = 0\n' > "$ST"; $GE --headless --frames 70 --wav build/nomusic.wav tests/carts/tone > /dev/null 2>&1
    got=$(python3 -I tests/wav_check.py build/nomusic.wav 0.1 0.45); case "$got" in *"freq 440"*) ok ;; *) bad "music_volume 0 leaves notes alone" "$got" ;; esac
    $GE --headless --frames 130 --wav build/nomusic2.wav tests/carts/music > /dev/null 2>&1
    got=$(python3 -I tests/wav_check.py build/nomusic2.wav 0.1 0.7); case "$got" in "peak 0 "*) ok ;; *) bad "music_volume 0 silences the music" "$got" ;; esac
    rm -f "$ST"
fi

# ---- the tile editor. {f8} hides the file tree, so the editor has the whole width.
# The tileset is the canvas, at 6x from (0,10), and tile 0 is selected: its pixel (x, y)
# is clicked at (3 + 6x, 13 + 6y). In the tools window, shade cell i (shade i * 255 / 63) is at
# (368 + (i mod 4) * 8, 61 + (i / 4) * 8); the preview window is at (276,12) ----
TT=$TC/t/tiles/tile-0.g64
row() {     # row <name> <tile> <row> <expected>: from the tileset's rows (one per line, two characters a pixel),
            # a pixel written as . (clear), * (shade 255) or [hl] (its two characters)
    got=$(awk -v l=$(( ($2 / 40) * 10 + $3 + 2 )) -v c=$(( ($2 % 40) * 20 + 1 )) 'NR == l { s = substr($0, c, 20); while (length(s) < 20) s = s "."
          out = ""; for (i = 1; i < 20; i += 2) { p = substr(s, i, 2); out = out (p == ".." ? "." : p == "3*" ? "*" : "[" p "]") }; print out }' "$TT" 2>/dev/null)
    [ "$got" = "$4" ] && ok || bad "$1: tile $2 row $3 is '$got', wanted '$4'" "$(cat "$TT" 2>/dev/null)"
}
edit "draw"      '{click:87,5}{f8}{click:3,13}{ctrl+s}';                       row "draw: tile 0 is selected at first" 0 0 '*.........'
edit "flip"      '{click:87,5}{f8}{click:3,13}{h}{ctrl+s}';                    row "flip" 0 0 '.........*'
# the wheel pans the sheet 40 px a step (6x: a click 3,13 lands 7 sheet pixels further), Shift+wheel
# across; Ctrl+wheel zooms around the mouse (6x to 4x, from the sheet's top left)
edit "wheel pans"       '{click:87,5}{f8}{mouse:3,13}{wheel:-1}{click:3,13}{ctrl+s}';  row "wheel pans up and down" 0 7 '*.........'
edit "shift+wheel pans" '{click:87,5}{f8}{mouse:3,13}{down:left shift}{wheel:-1}{up:left shift}{click:3,13}{ctrl+s}'; row "shift+wheel pans across" 0 0 '.......*..'
edit "ctrl+wheel zooms" '{click:87,5}{f8}{mouse:0,10}{down:left ctrl}{wheel:-1}{up:left ctrl}{click:5,13}{ctrl+s}'; row "ctrl+wheel zooms" 0 0 '.*........'
edit "select all" '{click:87,5}{f8}{click:3,13}{ctrl+a}{h}{ctrl+s}';         row "select all: H flips the whole sheet" 39 0 '.........*'
row "select all" 0 0 '..........'; said "select all" 'selected all 960 tiles'
edit "turn"      '{click:87,5}{f8}{click:3,13}{t}{ctrl+s}';                    row "turn" 0 0 '.........*'
edit "fill"      '{click:87,5}{f8}{f}{click:3,13}{ctrl+s}';                    row "fill" 0 9 '**********'
row "fill stays in the tile" 1 0 '..........'
edit "line"      '{click:87,5}{f8}{l}{click:3,19}{drag:57,19}{mouse:57,19}{ctrl+s}'; row "line" 0 1 '**********'
row "line" 0 0 '..........'
edit "stroke stops at the edge" '{click:87,5}{f8}{click:3,19}{drag:117,19}{mouse:117,19}{ctrl+s}'
row "stroke stops at the edge" 0 1 '**********'; row "stroke stops at the edge" 1 1 '..........'
edit "tile undo" '{click:87,5}{f8}{click:3,13}{click:15,13}{ctrl+z}{ctrl+s}';   row "tile undo" 0 0 '*.........'
edit "paste"     '{click:87,5}{f8}{click:3,13}{ctrl+c}{right}{ctrl+v}{ctrl+s}'; row "paste" 1 0 '*.........'
# a picture another program copied (tests/clip.png, 12x3: white, white / a grey (shade 100) / red at (11,2), made grey: shade 76)
export GOOBERENGINE_CLIPBOARD_PNG=$PWD/tests/clip.png
edit "paste picture" '{click:87,5}{f8}{right}{ctrl+v}{ctrl+s}';   row "paste picture" 1 0 '**........'; row "paste picture" 1 1 '[1A].........'
row "paste picture: on into the next tile" 2 2 '.[1c]........'; said "paste picture" 'pasted a 12x3 picture: 1 colored pixel made grey (by brightness)'
edit "copy here wins" '{click:87,5}{f8}{click:3,13}{ctrl+c}{right}{ctrl+v}{ctrl+s}'; row "copy here wins over a picture" 1 0 '*.........'
unset GOOBERENGINE_CLIPBOARD_PNG
edit "color"    '{click:87,5}{f8}{click:368,86}{click:3,13}{ctrl+s}';         row "color" 0 0 '[1l].........'
edit "right click picks" '{click:87,5}{f8}{click:368,86}{click:3,13}{click:368,61}{rclick:3,13}{mouse:3,13}{click:9,13}{ctrl+s}'
row "right click picks" 0 0 '[1l][1l]........'
edit "middle click picks" '{click:87,5}{f8}{click:3,13}{click:368,104}{mclick:3,13}{mouse:3,13}{click:9,13}{ctrl+s}'
row "middle click picks" 0 0 '**........'
edit "far tile"  '{click:87,5}{f8}{down}{down}{down}{right}{right}{click:123,173}{ctrl+s}'; row "far tile" 122 0 '*.........'
[ "$(head -1 "$TT")" = '!23' ] && ok || bad "a tileset is saved only as big as it's used" "$(head -1 "$TT")"
edit "select on sheet" '{click:87,5}{f8}{click:185,15}{click:183,13}{ctrl+s}';  row "select on sheet" 3 0 '*.........'
row "selecting doesn't paint" 3 1 '..........'
edit "preview is only shown" '{click:87,5}{f8}{click:3,13}{click:314,50}{ctrl+s}'; row "preview is only shown" 0 0 '*.........'
row "preview is only shown" 0 4 '..........'
edit "move window" '{click:87,5}{f8}{click:300,16}{drag:100,120}{mouse:100,120}{click:263,13}{click:261,13}{ctrl+s}'
row "move window: the sheet under it" 4 0 '...*......'
edit "tiles unsaved" '{click:87,5}{f8}{click:3,13}{esc}new t2{enter}';       said "tiles unsaved" 'unsaved changes in the tiles'

# a running cart's map_plot / tile_plot last only for that run
rm -rf "$TC" && mkdir -p "$TC/r"
printf 'print("m " + str(map_tile(1, 1)) + " " + str(tile_pixel(3, 0, 0)))\nmap_plot(1, 1, 9) : tile_plot(3, 0, 0, 5)\n' > "$TC/r/main.gb"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 30 --exec "run r" --exec "run r" 2>&1)
n=$(printf '%s\n' "$out" | grep -c '^m -1 -1$'); [ "$n" = 2 ] && ok || bad "runs start fresh" "$out"

# ---- the map editor (tree hidden): at the starting zoom, cell (x, y) is drawn at (x*10, 10 + y*10);
# in the picker, tile t is at (2 + (t mod 40) * 10, 20 + (t / 40) * 10) ----
MT=$TC/t/maps/map-0.g64
maprow() {  # maprow <name> <y> <expected cells, space separated: two characters each, .. = empty>
    got=$(awk -v l=$(( $2 + 2 )) 'NR == l { s = $0; sub(/(\.\.)+$/, "", s); out = ""; for (i = 1; i <= length(s); i += 2) out = out (i > 1 ? " " : "") substr(s, i, 2); print out }' "$MT" 2>/dev/null)
    [ "$got" = "$3" ] && ok || bad "$1: map row $2 is '$got', wanted '$3'" "$(head -4 "$MT" 2>/dev/null)"
}
edit "map pen"    '{click:97,5}{f8}{click:5,15}{drag:25,15}{mouse:25,15}{ctrl+s}';           maprow "map pen: tile 0 at first" 0 "00 00 00"
edit "map rect"   '{click:97,5}{f8}{r}{click:15,25}{drag:35,35}{mouse:35,35}{ctrl+s}'
maprow "map rect" 1 ".. 00 00 00"; maprow "map rect" 2 ".. 00 00 00"
edit "map fill"   '{click:97,5}{f8}{f}{click:55,55}{ctrl+s}';                                maprow "map fill" 95 "$(printf '00 %.0s' $(seq 159))00"
edit "map erase"  '{click:97,5}{f8}{click:5,15}{e}{click:5,15}{click:15,15}{ctrl+s}';        maprow "map erase" 0 ""
edit "map picker" '{click:97,5}{f8}{tab}{click:47,25}{click:5,15}{ctrl+s}';                  maprow "map picker" 0 "04"
edit "map block"  '{click:97,5}{f8}{tab}{click:17,25}{drag:27,35}{mouse:27,35}{click:5,15}{ctrl+s}'
maprow "map block" 0 "01 02"; maprow "map block" 1 "0F 0G"
edit "map tile 0" '{click:97,5}{f8}{]}{[}{click:5,15}{ctrl+s}';                              maprow "map tile 0" 0 "00"
edit "map pan"    '{click:97,5}{f8}{right}{right}{click:5,15}{ctrl+s}';                      maprow "map pan" 0 ".. .. 00"
edit "map wheel"  '{click:97,5}{f8}{mouse:5,15}{wheel:-1}{click:5,15}{ctrl+s}';               maprow "map wheel pans down 4 cells" 4 "00"; maprow "map wheel" 0 ""
edit "map shift wheel" '{click:97,5}{f8}{mouse:5,15}{down:left shift}{wheel:-1}{up:left shift}{click:5,15}{ctrl+s}'; maprow "map shift+wheel pans across" 0 ".. .. .. .. 00"
# zoomed all the way out (Ctrl+wheel at the top left: a cell a pixel) the whole map fits, and still pans
edit "map pans zoomed out" '{click:97,5}{f8}{mouse:0,10}{down:left ctrl}{wheel:-1}{wheel:-1}{wheel:-1}{up:left ctrl}{down:left shift}{wheel:1}{up:left shift}{click:45,15}{ctrl+s}'
maprow "map pans zoomed out" 5 ".. .. .. .. .. 00"
edit "map undo"   '{click:97,5}{f8}{click:5,15}{click:15,15}{ctrl+z}{ctrl+s}';               maprow "map undo" 0 "00"
edit "map resize" '{click:97,5}{f8}{ctrl+right}{ctrl+down}{ctrl+down}{ctrl+up}{ctrl+s}'
[ "$(head -1 "$MT")" = 44 ] && [ "$(sed -n 2p "$MT" | wc -c)" = 401 ] && ok || bad "map resize: wanted 5 x 5 screens" "$(head -c 300 "$MT")"
edit "map unsaved" '{click:97,5}{f8}{click:5,15}{esc}new t2{enter}';                         said "map unsaved" 'unsaved changes in the map'
# the tile editor's selection is the map's pen, and a tile picked in the map is selected there
edit "tiles pen"  '{click:87,5}{f8}{click:185,15}{click:35,5}{click:5,15}{ctrl+s}';                  maprow "tiles pen: tile 3 from the tile editor" 0 "03"
edit "tiles block pen" '{click:87,5}{f8}{click:65,15}{mouse:65,15}{down:left shift}{click:125,75}{mouse:125,75}{up:left shift}{click:35,5}{click:5,15}{ctrl+s}'
maprow "tiles block pen: a 2x2 stamp" 0 "01 02"; maprow "tiles block pen: a 2x2 stamp" 1 "0F 0G"
edit "tiles block drag" '{click:87,5}{f8}{click:65,15}{mouse:65,15}{down:left shift}{click:125,75}{mouse:125,75}{up:left shift}{click:35,5}{click:5,15}{drag:45,15}{mouse:45,15}{ctrl+s}'
maprow "tiles block drag: steps a block at a time" 0 "01 02 01 02 01 02"; maprow "tiles block drag" 1 "0F 0G 0F 0G 0F 0G"
# Shift+click outside the selection grows it to take that tile in, and keeps growing while dragged (here
# from tile 0 to a 3x2 block); a Shift+click inside it paints, and the selection stays as it is
edit "tiles region" '{click:87,5}{f8}{down:left shift}{click:65,45}{drag:125,75}{mouse:125,75}{up:left shift}{click:35,5}{click:5,15}{ctrl+s}'
maprow "tiles region: a 3x2 stamp" 0 "00 01 02"; maprow "tiles region: a 3x2 stamp" 1 "0E 0F 0G"
# a plain click outside the block selects just that tile again
edit "tiles click resets" '{click:87,5}{f8}{down:left shift}{click:65,75}{mouse:65,75}{up:left shift}{click:185,15}{mouse:185,15}{click:35,5}{click:5,15}{ctrl+s}'
maprow "tiles click resets: tile 3, 1x1" 0 "03"; maprow "tiles click resets: tile 3, 1x1" 1 ""
# off the sheet (zoomed out, so the background shows) Ctrl or Shift + click goes back to tile 0, 1x1;
# a plain click there leaves the selection alone (here a 2x2 from tile 3)
edit "tiles off sheet ctrl" '{click:87,5}{f8}{click:185,15}{mouse:185,15}{down:left shift}{click:245,75}{mouse:245,75}{up:left shift}{-}{-}{down:left ctrl}{click:20,30}{mouse:20,30}{up:left ctrl}{click:35,5}{click:5,15}{ctrl+s}'
maprow "tiles off sheet ctrl: tile 0, 1x1" 0 "00"; maprow "tiles off sheet ctrl: tile 0, 1x1" 1 ""
edit "tiles off sheet shift" '{click:87,5}{f8}{click:185,15}{mouse:185,15}{down:left shift}{click:245,75}{mouse:245,75}{up:left shift}{-}{-}{down:left shift}{click:20,30}{mouse:20,30}{up:left shift}{click:35,5}{click:5,15}{ctrl+s}'
maprow "tiles off sheet shift: tile 0, 1x1" 0 "00"
edit "tiles off sheet plain" '{click:87,5}{f8}{click:185,15}{mouse:185,15}{down:left shift}{click:245,75}{mouse:245,75}{up:left shift}{-}{-}{click:20,30}{mouse:20,30}{click:35,5}{click:5,15}{ctrl+s}'
maprow "tiles off sheet plain: still 2x2" 0 "03 04"; maprow "tiles off sheet plain: still 2x2" 1 "0H 0I"
GOOBERENGINE_CLIPBOARD_PNG=$PWD/tests/clip.png edit "paste picture: it selects" '{click:87,5}{f8}{ctrl+v}{click:35,5}{click:5,15}{ctrl+s}'
maprow "paste picture: the 2x1 it covers is the pen" 0 "00 01"
edit "tiles shift inside" '{click:87,5}{f8}{down:left shift}{click:65,75}{mouse:65,75}{click:3,13}{mouse:3,13}{up:left shift}{ctrl+s}{click:35,5}{click:5,15}{ctrl+s}'
maprow "tiles shift inside: still 2x2" 0 "00 01"; maprow "tiles shift inside: still 2x2" 1 "0E 0F"; row "tiles shift inside: it paints" 0 0 '*.........'
edit "map picks for tiles" '{click:97,5}{f8}{tab}{click:15,35}{mouse:15,35}{click:25,5}{click:63,73}{ctrl+s}';    row "map picks for tiles: tile 41 is selected" 41 0 '*.........'

# with Seedling's map: an unchanged save is byte-for-byte the same; right-click picks;
# select + copy makes a brush; a run sees unsaved edits
rm -rf "$TC" && mkdir -p "$TC" && cp -r carts/examples/seedling "$TC/s"
echo 'print("c " + str(map_tile(0, 0)))' > "$TC/s/main.gb"
GOOBERENGINE_CARTS=$TC $GE --headless --frames 30 --exec "load s" --type 'map{enter}{ctrl+s}' > /dev/null 2>&1
cmp -s carts/examples/seedling/maps/map.g64 "$TC/s/maps/map.g64" && ok || bad "map round trip" "$(diff carts/examples/seedling/maps/map.g64 "$TC/s/maps/map.g64" | head)"
MT=$TC/s/maps/map.g64
cell() { awk -v l=$(( $2 + 2 )) -v c=$(( $1 * 2 + 1 )) 'NR == l { print substr($0, c, 2) }' "$MT"; }
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 60 --exec "load s" \
      --type 'map{enter}{f8}{rclick:5,15}{click:55,65}{s}{click:5,15}{drag:25,25}{mouse:25,25}{ctrl+c}{click:105,115}{ctrl+s}' 2>&1)
got=$(cell 5 5); [ "$got" = 03 ] && ok || bad "map right-click pick: cell 5,5 is '$got'"
got="$(cell 10 10) $(cell 11 10) $(cell 12 10)"; [ "$got" = "03 03 03" ] && ok || bad "map copy brush: row 10 cells 10-12 are '$got'"
got=$(cell 10 11); [ "$got" = 03 ] && ok || bad "map copy brush: cell 10,11 is '$got'"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 60 --exec "load s" --type 'map{enter}{f8}{e}{click:5,15}{ctrl+r}' 2>&1)
said "map run unsaved" 'c -1'
# cell palettes: , and . step the brush's; a map with any is saved 3 characters a cell,
# and one saved that way comes back byte-for-byte
rm -rf "$TC/s" && cp -r carts/examples/seedling "$TC/s"
GOOBERENGINE_CARTS=$TC $GE --headless --frames 60 --exec "load s" --type 'map{enter}{f8}{rclick:5,15}...,{click:55,65}{ctrl+s}' > /dev/null 2>&1
cell3() { awk -v l=$(( $2 + 2 )) -v c=$(( $1 * 3 + 1 )) 'NR == l { print substr($0, c, 3) }' "$MT"; }
got="$(cell3 5 5) $(cell3 0 0)"; [ "$got" = "032 030" ] && ok || bad "map brush palette: cells 5,5 and 0,0 are '$got'"
cp -r tests/carts/map_pal "$TC/p"
GOOBERENGINE_CARTS=$TC $GE --headless --frames 30 --exec "load p" --type 'map{enter}{ctrl+s}' > /dev/null 2>&1
cmp -s tests/carts/map_pal/maps/map-0.g64 "$TC/p/maps/map-0.g64" && ok || bad "map palettes round trip" "$(diff tests/carts/map_pal/maps/map-0.g64 "$TC/p/maps/map-0.g64" | head)"

# ---- the file tree (shown by default, 72 px wide): rows from y 11, 10 px each, with a 1 px
# separator above every section but the first:
# code, main.gb, tiles, tileset, maps, map, sfx, sfx, music, music. + is at x 66 ----
rm -rf "$TC" && mkdir -p "$TC"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 200 --exec "new t" --type '{click:97,5}{click:66,57}{click:77,15}{ctrl+s}' 2>&1)
[ -f "$TC/t/maps/map-1.g64" ] && [ ! -f "$TC/t/maps/map-0.g64" ] && ok || bad "tree +: a new map" "$out$(ls -R "$TC/t")"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 200 --exec "load t" --type 'edit{enter}{click:66,15}x = 2{ctrl+s}{click:20,25}' 2>&1)
grep -qxF 'x = 2' "$TC/t/code-1.gb" 2>/dev/null && ok || bad "tree +: a new .gb file" "$out"
said "tree: switch file" '[editor] saved code-1 ('
# a new .gb file isn't on disk until saved: left blank, it keeps its row (code, main.gb, code-1)
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 200 --exec "new u" --type '{click:66,15}{click:20,25}{click:20,35}y = 3{ctrl+s}' 2>&1)
grep -qxF 'y = 3' "$TC/u/code-1.gb" 2>/dev/null && ok || bad "tree: a blank new .gb file stays listed" "$out$(ls "$TC/u")"
printf 'include "lib.gb"\nboom()\n' > "$TC/t/main.gb"; printf 'function boom()\n  local a:int[2]\n  a[5] = 1\nendfunction\n' > "$TC/t/lib.gb"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 60 --exec "load t" --type 'edit{enter}{ctrl+r}' 2>&1)
said "error in an include opens it" '[editor] line 3: Array index 5'
printf 'local function boom()\nendfunction\n' > "$TC/t/lib.gb"     # a local function belongs to its file
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 60 --exec "load t" --type 'edit{enter}{ctrl+r}' 2>&1)
said "another file's function is private" "[editor] line 2: 'boom' is a local function of lib.gb, and only that file can call it"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 60 --exec "load t" --type 'tiles{enter}{click:30,87}{ctrl+s}' 2>&1)
said "tree: open a map from the tile editor" '[map] saved maps/map-1.g64'
# folding: a click on a section's name folds its files away (rows move up), again brings them back
edit "tree fold"     '{click:20,15}{click:30,36}{ctrl+s}';               said "tree fold: the rows move up" '[tiles] saved tiles/tile-0.g64'
edit "tree unfold"   '{click:20,15}{click:20,15}{click:30,25}{ctrl+end}{enter}zzz{ctrl+s}'; has "tree unfold" 'zzz'
edit "tree + unfolds" '{click:97,5}{click:20,57}{click:66,57}{ctrl+s}'
[ -f "$TC/t/maps/map-1.g64" ] && ok || bad "tree + on a folded section: a new map" "$out$(ls -R "$TC/t")"
# right-click a file: rename (type, Enter) or delete (y). Rows here: code, main.gb, extra.gb,
# tiles, tileset (slot 0), tiles-1, maps, map (slot 0), map-1 (from y 11, 10 px each, 1 px more above a section); the menu's
# two lines follow the row
rm -rf "$TC" && mkdir -p "$TC" && cp -r tests/carts/slots "$TC/s" && printf 'x = 1\n' > "$TC/s/extra.gb"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 200 --exec "load s" \
      --type 'tiles{enter}{rclick:30,56}{click:30,66}{backspace}{backspace}{backspace}cave{enter}{click:77,5}{rclick:30,35}{click:30,45}{backspace}{backspace}{backspace}{backspace}{backspace}lib{enter}{rclick:30,97}{click:30,117}y{rclick:30,25}' 2>&1)
said "tree rename" 'renamed tileset to tilecave'
[ -f "$TC/s/tiles/tilecave.g64" ] && [ ! -f "$TC/s/tiles/tileset.g64" ] && ok || bad "tree rename: the file moves" "$(ls -R "$TC/s")"
grep -qxF 'slot tiles 0 = tilecave' "$TC/s/header.txt" 2>/dev/null && ok || bad "tree rename: the slot goes with the file" "$(cat "$TC/s/header.txt" 2>&1)"
said "tree rename code" 'renamed extra to lib'
[ -f "$TC/s/lib.gb" ] && [ ! -f "$TC/s/extra.gb" ] && ok || bad "tree rename code: the file moves" "$(ls "$TC/s")"
said "tree delete" 'deleted map-1'
[ ! -f "$TC/s/maps/map-1.g64" ] && [ -f "$TC/s/maps/map.g64" ] && ok || bad "tree delete: only map-1 goes" "$(ls -R "$TC/s")"
said "main stays" 'main stays'
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 100 --exec "load s" --type 'map{enter}{rclick:30,87}{click:30,107}n' 2>&1)
[ -f "$TC/s/maps/map.g64" ] && ok || bad "tree delete: n keeps the file" "$out"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 100 --exec "load s" --type 'tiles{enter}{rclick:30,66}{click:30,76}{backspace}{backspace}{backspace}{backspace}{backspace}{backspace}{backspace}{backspace}tilecave{enter}' 2>&1)
said "tree rename: a name in use" 'tiles/tilecave.g64 already exists'

# slots: the number right of a file (x >= GUTTER, 62) is the slot it loads into when the game runs.
# A click puts it in the lowest free slot or takes it out; a right-click moves it to the next
# one, swapping with the file there. header.txt keeps them (a slot changing says nothing: the column shows it).
slotted() { grep -qxF -- "$2" "$TC/s/header.txt" 2>/dev/null && ok || bad "$1: header.txt has no line '$2'" "$out$(cat "$TC/s/header.txt" 2>&1)"; }
rm -rf "$TC" && mkdir -p "$TC" && cp -r tests/carts/slots "$TC/s" && printf 'x = 1\n' > "$TC/s/extra.gb"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 200 --exec "load s" \
      --type 'edit{enter}{click:66,35}{click:66,66}{rclick:66,66}{click:66,56}{click:66,97}{rclick:66,87}{click:66,25}' 2>&1)
grep -qF 'slot code' "$TC/s/header.txt" && bad "slot: code has no slots (a click on extra's gutter does nothing)" "$(cat "$TC/s/header.txt")" || ok
slotted "slot: a right-click moves on" 'slot tiles 2 = tiles-1'
grep -qF 'tileset' "$TC/s/header.txt" && bad "slot: tileset is out" "$(cat "$TC/s/header.txt")" || ok
slotted "slot: a right-click swaps"   'slot maps 1 = map'
slotted "slot: ...with the one there" 'slot maps 0 = map-1'
printf '%s' "$out" | grep -q '\[tree\].*main' && bad "slot: a click on code's gutter says nothing" "$out" || ok
grep -qxF 'title = s' "$TC/s/header.txt" && ok || bad "slot: a header.txt is made with a title" "$(cat "$TC/s/header.txt")"
printf 'title = keep me\n# a comment\nslot tiles 4 = tiles-1\n' > "$TC/s/header.txt"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 100 --exec "load s" --type 'tiles{enter}{click:66,56}' 2>&1)
grep -qF 'tiles-1' "$TC/s/header.txt" && bad "slot: slotted files come first (the click took tiles-1 out)" "$(cat "$TC/s/header.txt")" || ok
slotted "slot: every slot empty"          'slots = none'
slotted "slot: header.txt keeps its lines"  '# a comment'
slotted "slot: ...and its title"          'title = keep me'
# running: slotted files are loaded before the first line; an old "slot code" line is ignored
expect "autoload"          tests/carts/autoload "auto -1 937 80x24 60 42 lib,main"
expect "autoload: bad slot" tests/carts/autoload "map slot 5: no maps/gone.g64"

# ---- sound: the synth's pitch and timing, measured from a recording ----
if command -v python3 > /dev/null; then
    $GE --headless --frames 70 --wav build/tone.wav tests/carts/tone > /dev/null 2>&1
    got=$(python3 -I tests/wav_check.py build/tone.wav 0.1 0.45)
    case "$got" in *"freq 440"*) ok ;; *) bad "note A-4 is 440 Hz" "$got" ;; esac
    got=$(python3 -I tests/wav_check.py build/tone.wav 0.6 1.0)
    case "$got" in "peak 0 "*) ok ;; *) bad "voice_stop silences" "$got" ;; esac
    $GE --headless --frames 70 --wav build/inst.wav tests/carts/instrument > /dev/null 2>&1   # wave 8 = sfx 0
    got=$(python3 -I tests/wav_check.py build/inst.wav 0.1 0.45)
    case "$got" in *"freq 880"*) ok ;; *) bad "an instrument step at C-5 plays A-4 an octave up" "$got" ;; esac
    out=$($GE --headless --frames 70 --wav build/sfx.wav tests/carts/sfx 2>&1)
    got=$(python3 -I tests/wav_check.py build/sfx.wav 0.75 1.1)
    case "$got" in "peak 0 "*) ok ;; *) bad "an sfx ends" "$got" ;; esac
else
    echo "(no python3: skipping the recorded-sound checks)"
fi
out=$($GE --headless --frames 70 tests/carts/sfx 2>&1)
said "voice_sfx" 'voice 3 plays 2'; said "sfx ends" 'after -1'
printf 'sfx(64)\n' > build/bad_sfx.gb && mkdir -p build/bad_sfx && mv build/bad_sfx.gb build/bad_sfx/main.gb
out=$($GE --headless --frames 10 build/bad_sfx 2>&1); said "sfx range" 'sfx: 64 out of range'

# ---- the sound editor: Z row = notes, 1-7 = volume, Tab = effect ----
# sfx/sfx.g64 is "!7" + (sound effects - 1), 8 wave lines, then one line per sfx:
# speed-1 (two characters: 0L is 48) length-1 loop loop, then 32 steps of pitch wave volume effect (C-4 = o, so a rest is o000)
ST=$TC/t/sfx/sfx-0.g64
sfxhas() { grep -q -- "$2" "$ST" 2>/dev/null && ok || bad "$1: sfx/sfx.g64 has no '$2'" "$(cat "$ST" 2>/dev/null)"; }
edit "notes"       '{click:107,5}{f8}zx{ctrl+s}';                                 sfxhas "notes" '^0Lv00o050q050o000'
edit "volume"      '{click:107,5}{f8}z{left}7{ctrl+s}';                           sfxhas "volume" '^0Lv00o070'
edit "effect"      '{click:107,5}{f8}z{left}{tab}{ctrl+s}';                       sfxhas "effect" '^0Lv00o051'
edit "octave"      '{click:107,5}{f8}{]}z{ctrl+s}';                               sfxhas "octave" '^0Lv00A050'
edit "oct click"   '{click:107,5}{f8}{click:324,15}z{ctrl+s}';                     sfxhas "oct click" '^0Lv00A050'
edit "oct rclick"  '{click:107,5}{f8}{click:324,15}{rclick:324,15}z{ctrl+s}';      sfxhas "oct rclick" '^0Lv00o050'
edit "wave pen"   '{click:107,5}{f8}.z{ctrl+s}';                                 sfxhas "wave pen" '^0Lv00o150'
edit "length"      '{click:107,5}{f8}zxc{left}{ctrl+l}{ctrl+s}';                  sfxhas "length" '^0L200o050q050s050'
edit "loop"        '{click:107,5}{f8}z{ctrl+b}{right}{right}{ctrl+e}{ctrl+s}';    sfxhas "loop" '^0Lv14o050'
edit "loop drag"   '{click:107,5}{f8}z{click:111,150}{drag:76,150}{ctrl+s}';       sfxhas "loop drag" '^0Lv15o050'
edit "loop clear"  '{click:107,5}{f8}z{click:111,150}{drag:76,150}{rclick:90,150}{ctrl+s}'; sfxhas "loop clear" '^0Lv00o050'
edit "speed"       '{click:107,5}{f8}z{-}{-}{ctrl+s}';                            sfxhas "speed" '^0Jv00o050'
edit "speed shift" '{click:107,5}{f8}z{shift+-}{ctrl+s}';                          sfxhas "speed shift" '^0Fv00o050'
edit "next sfx"    '{click:107,5}{f8}{pgdn}z{ctrl+s}';                            sfxhas "next sfx" '^!71$'; sfxhas "next sfx 2" '^0Lv00o050'
edit "draw pitch"  '{click:107,5}{f8}{click:71,57}{ctrl+s}';                      sfxhas "draw pitch" '^0Lv00u050'
edit "draw wave"   '{click:107,5}{f8}{click:67,223}{ctrl+s}';                     sfxhas "draw wave" '^0fffffffffffffff0000000000000000$'
edit "sound undo"  '{click:107,5}{f8}z{ctrl+z}{ctrl+s}'
[ "$(sed -n 1p "$ST") $(sed -n 10p "$ST")" = "!70 0Lv00$(printf 'o000%.0s' $(seq 32))" ] && ok || bad "sound undo: sfx.g64 still has an sfx" "$(cat "$ST")"
edit "sound unsaved" '{click:107,5}{f8}z{esc}new t2{enter}';                      said "sound unsaved" 'unsaved changes in the sound'
rm -rf "$TC" && mkdir -p "$TC" && cp -r carts/examples/seedling "$TC/s"
GOOBERENGINE_CARTS=$TC $GE --headless --frames 20 --exec "load s" --type 'sound{enter}{ctrl+s}' > /dev/null 2>&1
cmp -s carts/examples/seedling/sfx/sfx.g64 "$TC/s/sfx/sfx.g64" && ok || bad "sfx round trip" "$(diff carts/examples/seedling/sfx/sfx.g64 "$TC/s/sfx/sfx.g64" | head)"

# ---- music: timing, pitch and the end of the song ----
out=$($GE --headless --frames 130 --wav build/music.wav tests/carts/music 2>&1)
said "music row" 'row 10 voice -3'; said "music ends" 'end -1 -1'
out=$($GE --headless --frames 40 tests/carts/music_short 2>&1); said "short pattern ends early" 'short 0 2'
out=$($GE --headless --frames 60 tests/carts/music_speed 2>&1)
said "a pattern's own speed" 'a 0 2'; said "a speed cell" 'b 1 3'
if command -v python3 > /dev/null; then
    got=$(python3 -I tests/wav_check.py build/music.wav 0.1 0.7)
    case "$got" in *"freq 440"*) ok ;; *) bad "music A-4 is 440 Hz" "$got" ;; esac
    got=$(python3 -I tests/wav_check.py build/music.wav 0.9 1.5)
    case "$got" in "peak 0 "*) ok ;; *) bad "note off silences" "$got" ;; esac
fi

# ---- the music editor: the cursor starts on track 1's note field ----
# music/music.g64 is !, speed-1 (two characters), order entries-1, patterns-1, tracks-1, then the order (00 = pattern 0,
# 10 = jump to entry 0, .. = stop), then 64 rows a pattern: pitch wave volume effect, .... empty, ==== off, ~~SS speed
MU=$TC/t/music/mus-0.g64
mushas() { grep -qxF -- "$2" "$MU" 2>/dev/null && ok || bad "$1: music.g64 has no line '$2'" "$(head -12 "$MU" 2>/dev/null)"; }
muhead() { [ "$(head -2 "$MU" 2>/dev/null | tr '\n' ' ')" = "$2" ] && ok || bad "$1: music.g64 starts '$(head -2 "$MU" 2>/dev/null | tr '\n' ' ')', wanted '$2'"; }
edit "mus note"    '{click:117,5}{f8}z{ctrl+s}';                               mushas "mus note" 'o050'
muhead "mus tracks" '!0L000 00 '
edit "mus wave"    '{click:117,5}{f8}z{up}{right}n{ctrl+s}';                   mushas "mus wave" 'og50'
edit "mus vol"     '{click:117,5}{f8}z{up}{right}{right}7{ctrl+s}';            mushas "mus vol" 'o070'
edit "mus fx"      '{click:117,5}{f8}z{up}{right}{right}{right}v{ctrl+s}';     mushas "mus fx" 'o052'
edit "mus off"     '{click:117,5}{f8}1{ctrl+s}';                               mushas "mus off" '===='
edit "mus track"   '{click:117,5}{f8}{tab}q{ctrl+s}';                          mushas "mus track" '....A050'
edit "mus order"   '{click:117,5}{f8}{ctrl+right}{ctrl+up}{ctrl+up}z{ctrl+s}'; muhead "mus order" '!0L110 0001 '
[ "$(sed -n 69p "$MU")" = o050 ] && ok || bad "mus order pattern: pattern 1 row 0 is '$(sed -n 69p "$MU")'"
edit "mus jump"    '{click:117,5}{f8}{ctrl+right}{ctrl+j}{ctrl+s}';            muhead "mus jump" '!0L100 0010 '
edit "mus speed"   '{click:117,5}{f8}-{ctrl+s}';                               muhead "mus speed" '!0K000 00 '
edit "mus length"  '{click:117,5}{f8}{pagedown}{up}{ctrl+l}{ctrl+s}'
[ "$(tail -1 "$MU")" = 7 ] && ok || bad "mus length: Ctrl+L on row 7 ends the pattern at 8 rows" "$(tail -3 "$MU")"
edit "mus length again" '{click:117,5}{f8}{pagedown}{up}{ctrl+l}{ctrl+l}{ctrl+s}'
[ "$(tail -1 "$MU")" = '*' ] && ok || bad "mus length again: all 64 rows" "$(tail -3 "$MU")"
edit "mus speed cell" '{click:117,5}{f8}2={ctrl+s}';                          [ "$(sed -n 4p "$MU")" = '~~0M' ] && ok || bad "mus speed cell: row 0 is '$(sed -n 4p "$MU")'"
edit "mus pattern speed" '{click:117,5}{f8}{ctrl+=}{ctrl+s}'
[ "$(tail -2 "$MU" | tr '\n' ' ')" = '* 0M ' ] && ok || bad "mus pattern speed: wanted lengths *, speeds 0M" "$(tail -3 "$MU")"
edit "mus pattern speed off" '{click:117,5}{f8}{ctrl+=}{ctrl+0}{ctrl+s}'
[ "$(wc -l < "$MU")" = 69 ] && [ "$(tail -1 "$MU")" = '*' ] && ok || bad "mus pattern speed off: a lengths line (64 rows), no speeds line" "$(tail -3 "$MU")"
edit "mus 64 rows" '{click:117,5}{f8}{end}{ctrl+l}z{ctrl+s}'
[ "$(sed -n 67p "$MU") $(tail -1 "$MU")" = 'o050 *' ] && ok || bad "mus 64 rows: row 63 and the length are '$(sed -n 67p "$MU") $(tail -1 "$MU")'" "$(tail -3 "$MU")"
edit "mus undo"    '{click:117,5}{f8}z{ctrl+z}{ctrl+s}'
[ "$(sed 1,2d "$MU" | grep -vcE '^(\.*|\*)$')" = 0 ] && ok || bad "mus undo: music.g64 still has notes" "$(cat "$MU")"
# the piano roll (Ctrl+P), tree hidden: columns 5 px from x 66 (after the strip on the left), a pitch every 6 px up from y 224;
# with no notes it opens on pitches 13-46, so C-4 (24, 'o') is the lane around y 155
edit "roll draw"   '{click:117,5}{f8}{ctrl+p}{click:68,155}{drag:83,155}{ctrl+s}'
[ "$(sed -n 4p "$MU") $(sed -n 8p "$MU")" = "o050 ====" ] && ok || bad "roll draw: rows 0 and 4 are '$(sed -n 4p "$MU") $(sed -n 8p "$MU")'" "$(head -10 "$MU")"
[ "$(sed -n 5,7p "$MU" | grep -vcE '^(\.*|\*)$')" = 0 ] && ok || bad "roll draw: rows 1-3 carry the note on" "$(head -10 "$MU")"
edit "roll pitch"  '{click:117,5}{f8}{ctrl+p}{click:68,149}{ctrl+s}';          mushas "roll pitch" 'p050'
edit "roll erase"  '{click:117,5}{f8}{ctrl+p}{click:68,155}{drag:83,155}{rclick:76,100}{ctrl+s}'
[ "$(sed 1,2d "$MU" | grep -vcE '^(\.*|\*)$')" = 0 ] && ok || bad "roll erase: music.g64 still has notes" "$(head -10 "$MU")"
edit "roll undo"   '{click:117,5}{f8}{ctrl+p}{click:68,155}{drag:83,155}{ctrl+z}{ctrl+s}'
[ "$(sed 1,2d "$MU" | grep -vcE '^(\.*|\*)$')" = 0 ] && ok || bad "roll undo: one stroke, one undo" "$(head -10 "$MU")"
edit "roll keys"   '{click:117,5}{f8}{ctrl+p}{right}{right}c{ctrl+s}';         [ "$(sed -n 6p "$MU")" = s050 ] && ok || bad "roll keys: row 2 is '$(sed -n 6p "$MU")'"
edit "mus unsaved" '{click:117,5}{f8}z{esc}new t2{enter}';                     said "mus unsaved" 'unsaved changes in the music'
rm -rf "$TC" && mkdir -p "$TC" && cp -r carts/examples/seedling "$TC/s"
GOOBERENGINE_CARTS=$TC $GE --headless --frames 20 --exec "load s" --type 'music{enter}{ctrl+s}' > /dev/null 2>&1
cmp -s carts/examples/seedling/music/music.g64 "$TC/s/music/music.g64" && ok || bad "music round trip" "$(diff carts/examples/seedling/music/music.g64 "$TC/s/music/music.g64" | head)"
rm -rf "$TC" && mkdir -p "$TC" && cp -r tests/carts/music_short "$TC/s"
GOOBERENGINE_CARTS=$TC $GE --headless --frames 20 --exec "load s" --type 'music{enter}{ctrl+s}' > /dev/null 2>&1
cmp -s tests/carts/music_short/music/music.g64 "$TC/s/music/music.g64" && ok || bad "short pattern round trip" "$(diff tests/carts/music_short/music/music.g64 "$TC/s/music/music.g64" | head)"

# ---- fonts: a cart's text() uses its font slot; fonts/font.g64 is slot 0 ----
out=$($GE --headless --frames 8 tests/carts/font 2>&1)
said "own font" 'own 255 255 0 5x10'; said "swap_font: a 6 x 12 font" 'alt 255 0 255 1 6x12 18'
said "empty font slot: the built-in font" 'empty 0 255 6'; said "swap_font: empty slot" 'swap_font: slot 2 is empty'
rm -rf "$TC" && mkdir -p "$TC" && cp -r tests/carts/font "$TC/f"
GOOBERENGINE_CARTS=$TC $GE --headless --frames 20 --exec "load f" --type 'font{enter}{ctrl+s}' > /dev/null 2>&1
[ "$(wc -l < "$TC/f/fonts/font.g64")" = 71 ] && cmp -s tests/carts/font/fonts/font.g64 "$TC/f/fonts/font.g64" && ok || bad "font round trip" "$(diff tests/carts/font/fonts/font.g64 "$TC/f/fonts/font.g64" | head)"
printf '%s\n' 59 > "$TC/f/fonts/font.g64"
for c in $(seq 32 127); do [ $c = 65 ] && echo 0syy+yyy00 || echo 0000000000; done >> "$TC/f/fonts/font.g64"
GOOBERENGINE_CARTS=$TC $GE --headless --frames 20 --exec "load f" --type 'font{enter}{ctrl+s}' > /dev/null 2>&1
[ "$(wc -l < "$TC/f/fonts/font.g64")" = 71 ] && [ "$(sed -n 41p "$TC/f/fonts/font.g64")" = 0syy+yyy00 ] && ok || bad "an old font: its A is the letter a, saved in the new form" "$(sed -n 1,3p "$TC/f/fonts/font.g64")"
# EXPORT FONT: the font as a picture, 16 glyphs a row (70: 5 rows), white where a pixel is set
rm -rf "$TC/f" && cp -r tests/carts/font "$TC/f"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 10 --exec "load f" --exec "export font" 2>&1); said "export font" "wrote $TC/f-font.png"
# its font is 5 x 10 with "a" a solid block: 80 x 50, and "a" (the 40th glyph: row 2, column 7) is white, the space clear
got=$(python3 -c '
import sys, zlib, struct
d = open(sys.argv[1], "rb").read()[8:]; idat = b""; hd = None
while d:
    n, t = struct.unpack(">I4s", d[:8])
    if t == b"IHDR": hd = struct.unpack(">II", d[8:16])
    if t == b"IDAT": idat += d[8:8 + n]
    d = d[12 + n:]
w, h = hd; raw = zlib.decompress(idat)
px = lambda x, y: raw[y * (w * 4 + 1) + 1 + x * 4:][:4]
print(w, h, px(37, 25).hex(), px(2, 5).hex())' "$TC/f-font.png" 2>&1)
[ "$got" = "80 50 ffffffff 00000000" ] && ok || bad "export font: the picture" "$got"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 10 --exec "load f" --exec "export font $TC/myfont" 2>&1); [ -s "$TC/myfont.png" ] && ok || bad "export font file: .png added" "$out"
rm -rf build/badfont && cp -r tests/carts/font build/badfont && sed -i 1s/49/kk/ build/badfont/fonts/font.g64
out=$($GE --headless --frames 5 build/badfont 2>&1); said "font too big" 'font.g64: is 21 x 21; a font is 4 x 4 to 20 x 20'
rm -f build/fontcart.zip; $GE --headless --frames 5 --exec "load tests/carts/font" --exec "export $PWD/build/fontcart.zip" > /dev/null 2>&1
unzip -l build/fontcart.zip 2>/dev/null | grep -q ' font/fonts/alt.g64$' && ok || bad "an exported .zip carries the cart's fonts" "$(unzip -l build/fontcart.zip 2>&1)"

# ---- the font editor. With the tree hidden, a 6 x 10 font's canvas is 12 px a pixel from (325,13):
# pixel (x, y) of the cell is clicked at (331 + 12x, 19 + 12y). The file has one case of letters, so
# A-Z (65-90) aren't in it: character c is line c - 30 of the file, or c - 56 after A-Z, one character
# a row: its top bit (32, "w") is the leftmost pixel. a-z hold the letters as drawn: the capitals ----
FT=$TC/t/fonts/font-0.g64
glyph() { local n=$(( $2 > 90 ? $2 - 56 : $2 - 30 )); got=$(sed -n "${n}p" "$FT" 2>/dev/null); [ "$got" = "$3" ] && ok || bad "$1: character $2 is '$got', wanted '$3'" "$(head -3 "$FT" 2>/dev/null)"; }
edit "font default"   '{click:127,5}{ctrl+s}';                                    glyph "font default" 97 00sy+yyy00
[ "$(head -1 "$FT")" = 59 ] && [ "$(wc -l < "$FT")" = 71 ] && ok || bad "the built-in font is 59 then 70 lines" "$(head -2 "$FT")"
edit "font draw"      '{click:127,5}{f8}a{del}{click:331,19}{ctrl+s}';            glyph "font draw" 97 w000000000
edit "font erase"     '{click:127,5}{f8}a{rclick:343,43}{ctrl+s}';                glyph "font erase" 97 00cy+yyy00
edit "font padding is drawable" '{click:127,5}{f8}a{del}{click:391,127}{ctrl+s}'; glyph "font padding is drawable" 97 0000000001
edit "font stroke"    '{click:127,5}{f8}z{del}{click:331,19}{drag:331,127}{mouse:331,127}{ctrl+s}'; glyph "font stroke" 122 wwwwwwwwww
edit "font type picks" '{click:127,5}{f8}!{del}{ctrl+s}';                         glyph "font type picks" 33 0000000000
edit "font: A picks a"  '{click:127,5}{f8}A{del}{ctrl+s}';                        glyph "font: A picks a" 97 0000000000
edit "font grid"      '{click:127,5}{f8}{click:19,23}{del}{ctrl+s}';               glyph "font grid" 33 0000000000
edit "font built-in"  '{click:127,5}{f8}a{del}{ctrl+d}{ctrl+s}';                  glyph "font built-in" 97 00sy+yyy00
edit "font copy"      '{click:127,5}{f8}b{ctrl+c}a{ctrl+v}{ctrl+s}';               glyph "font copy" 97 00YyYyyY00
edit "font nudge"     '{click:127,5}{f8}a{shift+right}{ctrl+s}';                  glyph "font nudge" 97 00ehvhhh00
edit "font undo"      '{click:127,5}{f8}a{del}{ctrl+z}{ctrl+s}';                  glyph "font undo" 97 00sy+yyy00
edit "font size"      '{click:127,5}{f8}{ctrl+right}{ctrl+right}{ctrl+down}{ctrl+s}'
[ "$(head -1 "$FT")" = 7a ] && ok || bad "font size: 8 x 11 is '7a'" "$(head -1 "$FT")"
glyph "font size keeps the glyphs (8 wide: two characters a row)" 97 0000s0y0+0y0y0y0000000
edit "font smaller"   '{click:127,5}{f8}{ctrl+left}{ctrl+left}{ctrl+left}{ctrl+up}{ctrl+up}{ctrl+up}{ctrl+up}{ctrl+up}{ctrl+up}{ctrl+up}{ctrl+s}'
[ "$(head -1 "$FT")" = 33 ] && ok || bad "font size stops at 4 x 4" "$(head -1 "$FT")"
said "font size limit" 'a font is 4 x 4 to 20 x 20'
glyph "font smaller cuts the glyphs" 97 00sw
edit "font size undo" '{click:127,5}{f8}{ctrl+right}{ctrl+z}{ctrl+s}'
[ "$(head -1 "$FT")" = 59 ] && ok || bad "font size undo" "$(head -1 "$FT")"
edit "font unsaved"   '{click:127,5}{f8}a{del}{esc}new t2{enter}';                said "font unsaved" 'unsaved changes in the font'
edit "font run"       '{click:127,5}{f8}a{del}{ctrl+r}{esc}help{enter}';       said "font run" 'RUN [name]'   # the run lands in the console

# ---- polish: pal, save data, BROWSE, EXPORT / IMPORT ----
out=$($GE --headless --frames 5 --shot build/pal.png tests/carts/pal 2>&1); said "pal" 'pal 0 1 0 13 0 1111 1 1 0 13'
said "pal(-1) keeps each pixel's palette" 'keep -1 13 40'
said "pal: shade_at reads a mixed shade itself" 'dither 100 100 0'
out=$($GE --headless --frames 5 tests/carts/shade 2>&1); said "shade sets the pen" 'shade 1111'; said "shade past either end stops at 0 or 255" 'clamp 11'; said "shade() is shade(255)" 'default 1'
if command -v python3 > /dev/null; then      # shades 128 and 100 in palette 0, between grey 1 and 2: a screenshot has the nearer
    got="$(python3 -I tests/png_pixels.py build/pal.png 100 0 1) $(python3 -I tests/png_pixels.py build/pal.png 121 0 1)"
    [ "$got" = "aaaaaa aaaaaa 555555 555555" ] && ok || bad "a mixed shade in a screenshot" "$got"
fi
# ---- depth, blending, spray, textured quads ----
out=$($GE --headless --frames 5 tests/carts/depth 2>&1)
said "blend modes"      'blend 200 255 150 0 100 180 100 50 204 240 150 128'
said "blend: the palette is replaced, pal(-1) keeps it" 'blend pal 3 3 3 20'
said "depth buffer"     'depth 1 1 1 1 1 1'
said "spray"            'spray 1 0 1'
said "tex_quad"         'quad 256 170 0'
said "tex_quad_3d"      'quad3d 85 85 170 85'
SV=$PWD/build/saves; rm -rf "$SV"
out=$(GOOBERENGINE_SAVES=$SV $GE --headless --frames 5 tests/carts/savedata 2>&1)
out=$(GOOBERENGINE_SAVES=$SV $GE --headless --frames 5 tests/carts/savedata 2>&1)
said "save data" 'runs 2 note two|lines ~ tilde missing []'
printf 'save_data("bad key", "x")\n' > build/bad_sfx/main.gb
out=$(GOOBERENGINE_SAVES=$SV $GE --headless --frames 5 build/bad_sfx 2>&1); said "save key" "save_data: key 'bad key' must be"

rm -rf "$TC" && mkdir -p "$TC" && cp -r carts/hello "$TC/"
WAIT=$(printf '{mouse:0,0}%.0s' 1 2 3 4 5)
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 30 --type "${WAIT}{f8}" hello 2>&1)
[ ! -e "$TC/hello/label.txt" ] && ok || bad "F8 makes no label (there are no labels)"
cp -r carts/examples/seedling "$TC/"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 40 --exec browse --type '{down}{enter}{esc}' 2>&1)
said "browse runs" '> run seedling'

# export, then import under another name: every file comes back the same
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 5 --exec "load seedling" --exec export 2>&1)
said "export" "wrote $TC/seedling.zip"
unzip -l "$TC/seedling.zip" | grep -q ' seedling/main.gb$' && ok || bad "EXPORT zips the cart folder (seedling/main.gb ...)" "$(unzip -l "$TC/seedling.zip" 2>&1)"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 5 --exec "import $TC/seedling.zip copy" 2>&1)
said "import" "loaded Seedling"
diff -r -x '.*' -x '*.unsaved' carts/examples/seedling "$TC/copy" > /dev/null && ok || bad "import gives back every file unchanged" "$(diff -r -x '.*' -x '*.unsaved' carts/examples/seedling "$TC/copy" | head)"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 5 --exec "import $TC/seedling.zip copy" 2>&1)
said "import refuses a taken name" "cart 'copy' already exists"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 5 --exec "load seedling" --exec "export $TC/named" --exec "export $TC/x.gbcart" 2>&1)
said "export adds .zip" "wrote $TC/named.zip"; said "no more .gbcart" "carts are shared as .zip now"
[ ! -e "$TC/x.gbcart" ] && [ ! -e "$TC/x.gbcart.zip" ] && ok || bad "EXPORT x.gbcart wrote a file"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 5 --exec "import $TC/x.gbcart" 2>&1); said "import refuses .gbcart" "IMPORT takes a .zip"
head -c 2000 "$TC/seedling.zip" > "$TC/cut.zip"
out=$(GOOBERENGINE_CARTS=$TC $GE --headless --frames 5 --exec "import $TC/cut.zip" 2>&1)
said "cut-short zip" 'not a zip file'; [ ! -e "$TC/cut" ] && ok || bad "a bad zip leaves no folder behind"

# ---- IMPORT file.png: a picture into a tileset ----
PC=$PWD/build/pngcarts; rm -rf "$PC" && mkdir -p "$PC" && cp -r carts/examples/seedling "$PC/"
python3 -I - "$PC" <<'PY'
import sys, zlib, struct
d = sys.argv[1]
def png(path, w, h, ctype, depth, rows, extra=b""):   # rows: bytes per row; the filters cycle 0-4
    bpp = max(1, {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype] * depth // 8)
    out, prev = b"", bytes(len(rows[0]))
    for y, r in enumerate(rows):
        f = y % 5; enc = bytearray()
        for i, x in enumerate(r):
            a = r[i - bpp] if i >= bpp else 0; b = prev[i]; c = prev[i - bpp] if i >= bpp else 0
            p = a + b - c; pr = a if abs(p - a) <= abs(p - b) and abs(p - a) <= abs(p - c) else b if abs(p - b) <= abs(p - c) else c
            enc.append((x - [0, a, b, (a + b) // 2, pr][f]) & 255)
        out += bytes([f]) + enc; prev = r
    ck = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + ck(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, 0))
                           + extra + ck(b"IDAT", zlib.compress(out)) + ck(b"IEND", b""))
    return ck
W, H = 400, 240
v = lambda x, y: (x * 7 + y * 3) // 10 % 5          # 0-3 gray levels, 4 = transparent
ck = png(d + "/rgba.png", W, H, 6, 8, [bytes(sum(([0, 0, 0, 0] if v(x, y) == 4 else [v(x, y) * 85] * 3 + [255] for x in range(W)), [])) for y in range(H)])
pal = ck(b"PLTE", bytes(sum(([l] * 3 for l in (0, 85, 170, 255, 0)), []))) + ck(b"tRNS", bytes([255] * 4 + [0]))
png(d + "/Grey Tiles.png", W, H, 3, 4, [bytes(v(x, y) << 4 | v(x + 1, y) for x in range(0, W, 2)) for y in range(H)], pal)
png(d + "/off.png", 20, 10, 2, 8, [bytes([200, 100, 0] * 20)] * 10)      # orange: shade 119 by brightness
PY
want=$(python3 -I -c 'print("!Dn" + "".join(["00", "1l", "2G", "3*", ".."][(x * 7 + y * 3) // 10 % 5] for y in range(240) for x in range(400)))')
g64() { tr -d ' \n' < "$1"; }
out=$(GOOBERENGINE_CARTS=$PC $GE --headless --frames 5 --exec "load seedling" --exec "import $PC/rgba.png" --exec "import Grey Tiles.png" --exec "import $PC/off.png" --exec save 2>&1)
said "import a png" "imported into a new tiles/rgba: 4 shades"
said "import a png by a name with a space" "imported into a new tiles/Grey-Tiles: 4 shades"
said "import: colors made grey" "1 shade, 200 colored pixels made grey (by brightness)"
[ "$(g64 "$PC/seedling/tiles/rgba.g64")" = "$want" ] && ok || bad "an RGBA png comes in pixel for pixel"
[ "$(g64 "$PC/seedling/tiles/Grey-Tiles.g64")" = "$want" ] && ok || bad "an indexed png with tRNS comes in pixel for pixel"
[ "$(g64 "$PC/seedling/tiles/off.g64")" = "!10$(printf '1T%.0s' $(seq 200))" ] && ok || bad "a colored pixel takes its brightness" "$(cat "$PC/seedling/tiles/off.g64")"
out=$(GOOBERENGINE_CARTS=$PC $GE --headless --frames 20 --exec "load seedling" --exec "import $PC/off.png rgba" --type '{ctrl+z}{ctrl+s}' 2>&1)
said "import over a tileset" "imported into tiles/rgba"
[ "$(g64 "$PC/seedling/tiles/rgba.g64")" = "$want" ] && ok || bad "Ctrl+Z undoes an import"
printf 'not a png' > "$PC/bad.png"
out=$(GOOBERENGINE_CARTS=$PC $GE --headless --frames 5 --exec "load seedling" --exec "import $PC/bad.png" --exec "import nope.png" 2>&1)
said "import: not a png" "bad.png is not a PNG"; said "import: no such png" "no file 'nope.png'"
out=$(GOOBERENGINE_CARTS=$PC $GE --headless --frames 5 --exec "import $PC/rgba.png" 2>&1)
said "import a png into the untitled cart" "imported into a new tiles/rgba"

# ---- zipped carts: .zip / .tar.gz / .tar, unpacked into a folder on LOAD ----
ZC=$PWD/build/zcarts; rm -rf "$ZC" && mkdir -p "$ZC" && cp -r carts/examples/seedling "$ZC/"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec "load seedling" --exec export --exec "export $ZC/seed2.tar.gz" 2>&1)
said "export .zip by default" "wrote $ZC/seedling.zip"
said "export .tar.gz" "wrote $ZC/seed2.tar.gz"
unzip -tq "$ZC/seedling.zip" > /dev/null 2>&1 && ok || bad "unzip reads the exported .zip" "$(unzip -t "$ZC/seedling.zip" 2>&1 | tail -3)"
[ "$(wc -c < "$ZC/seedling.zip")" -lt "$(cat carts/examples/seedling/*.gb carts/examples/seedling/*/*.g64 | wc -c)" ] && ok || bad "the .zip is compressed"
rm -rf "$ZC/x" && mkdir "$ZC/x" && tar xzf "$ZC/seed2.tar.gz" -C "$ZC/x" && diff -r -x '.*' -x '*.unsaved' carts/examples/seedling "$ZC/x/seedling" > /dev/null && ok || bad "tar reads the exported .tar.gz"
rm -rf "$ZC/x" "$ZC/seedling"
(cd carts/examples && zip -qr9 "$ZC/rocket.zip" seedling && tar cf "$ZC/plain.tar" seedling)   # made by other tools, cart in a folder
python3 -I -c '
import zipfile, sys
with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("main.gb", "print(\"evil ran\")\n"); z.writestr("../escape.gb", "x"); z.writestr("tiles/../../up.gb", "x")
' "$ZC/evil.zip"
printf 'PK\003\004 junk' > "$ZC/junk.zip"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec dir 2>&1)
said "dir lists a zip by its title" "rocket.zip  Seedling 1 by GooberEngine examples"
said "dir: a bad zip" "junk.zip  (not a cart)"
grep -q "rocket.zip	.*	1	Seedling	" "$GOOBERENGINE_CACHE" && ok || bad "the stub is cached" "$(cat "$GOOBERENGINE_CACHE")"
sed -i 's/	Seedling	/	Cached	/' "$GOOBERENGINE_CACHE"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec dir 2>&1); said "dir reads the cache" "rocket.zip  Cached 1"
touch -d 2020-01-01 "$ZC/rocket.zip"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec dir 2>&1); said "a changed zip is read again" "rocket.zip  Seedling 1"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec "load rocket" 2>&1)
said "load a name finds its .zip" "unpacked $ZC/rocket"; said "load a .zip" "loaded Seedling"
diff -r -x '.*' -x '*.unsaved' carts/examples/seedling "$ZC/rocket" > /dev/null && ok || bad "a .zip unpacks every file unchanged" "$(diff -r -x '.*' -x '*.unsaved' carts/examples/seedling "$ZC/rocket" | head)"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec "load rocket.zip" 2>&1); said "load an unpacked .zip" "rocket.zip is unpacked already: loading rocket/"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec dir 2>&1)
printf '%s' "$out" | grep -q "rocket.zip" && bad "dir hides an unpacked .zip" "$out" || ok
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec "load plain.tar" 2>&1); said "load a .tar" "loaded Seedling"
# an older cart, whose header.txt was called cart.txt: read from a zip, renamed when the folder loads
OC=$PWD/build/ocarts; rm -rf "$OC" && mkdir -p "$OC/src" && cp -r carts/examples/seedling "$OC/src/" && mv "$OC/src/seedling/header.txt" "$OC/src/seedling/cart.txt"
(cd "$OC/src" && zip -qr9 "$OC/old.zip" seedling) && rm -rf "$OC/src"
out=$(GOOBERENGINE_CARTS=$OC $GE --headless --frames 5 --exec dir 2>&1); said "dir: an old zip's cart.txt" "old.zip  Seedling 1"
out=$(GOOBERENGINE_CARTS=$OC $GE --headless --frames 5 --exec "load old" 2>&1); said "load an old cart" "loaded Seedling"
[ -f "$OC/old/header.txt" ] && [ ! -f "$OC/old/cart.txt" ] && ok || bad "an old cart's cart.txt becomes header.txt" "$(ls "$OC/old")"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec "import $ZC/seed2.tar.gz other" 2>&1); said "import a .tar.gz under a name" "unpacked $ZC/other"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec "run evil" 2>&1); said "a zip's cart runs" "evil ran"
[ ! -e "$PWD/build/escape.gb" ] && [ ! -e "$ZC/escape.gb" ] && [ ! -e "$ZC/up.gb" ] && [ "$(ls "$ZC/evil")" = "main.gb" ] && ok || bad "a zip can't write outside its cart folder" "$(ls -R "$ZC/evil")"
out=$(GOOBERENGINE_CARTS=$ZC $GE --headless --frames 5 --exec "load junk.zip" 2>&1)
said "a bad zip" "not a zip file"; [ ! -e "$ZC/junk" ] && ok || bad "a bad zip leaves no folder behind"

# ---- the pad: d-pad + A B C + Start; keys Z (or Space) X C Enter ----
out=$($GE --headless --frames 30 --type 'zxc{enter}v ' tests/carts/pad 2>&1)
said "pad size" 'buttons 8 c 6'
got=$(printf '%s\n' "$out" | grep '^pad [ABCS]*$' | tr '\n' ' ')
[ "$got" = "pad A pad B pad C pad S pad A " ] && ok || bad "pad keys: got '$got'" "$out"
mkdir -p build/old_btn && printf 'strict\nprint(btn(BTN_Y))\n' > build/old_btn/main.gb
out=$($GE --check build/old_btn 2>&1); said "BTN_Y is gone" 'BTN_Y'

# ---- export: standalone games. Most checks need the player runtimes (make runtimes) ----
EX=$PWD/build/texport
rm -rf "$EX"
out=$(GOOBERENGINE_RUNTIMES=/nonexistent $GE --export linux examples/seedling "$EX" 2>&1); said "export without runtimes" 'make runtimes'
out=$($GE --export nowhere,else examples/seedling "$EX" 2>&1); said "export: bad target" 'EXPORT takes'
if [ -x runtimes/player-linux-x86_64 ] && [ -f runtimes/player-windows-x86_64.exe ] && [ -f runtimes/web/player.wasm ]; then
    out=$($GE --export all examples/seedling "$EX" 2>&1); said "export all" 'seedling-web.zip'
    [ "$(tail -c 8 "$EX/seedling-linux-x86_64")" = GOOBERZP ] && ok || bad "linux game ends in the packed-cart trailer"
    [ "$(tail -c 8 "$EX/seedling-windows.exe")" = GOOBERZP ] && ok || bad "windows game ends in the packed-cart trailer"
    out=$("$EX/seedling-linux-x86_64" --headless --frames 60 --shot "$EX/game.png" 2>&1) && [ -s "$EX/game.png" ] && ok || bad "exported game runs" "$out"
    $GE --headless --frames 60 --shot "$EX/engine.png" examples/seedling >/dev/null 2>&1
    cmp -s "$EX/game.png" "$EX/engine.png" && ok || bad "exported game draws what the engine draws"
    grep -q 'data-name="seedling"' "$EX/seedling-web/index.html" && ! grep -q '__GE_' "$EX/seedling-web/index.html" && ok || bad "web index.html has the cart in it"
    [ -s "$EX/seedling-web/player.wasm" ] && [ -s "$EX/seedling-web.zip" ] && ok || bad "web export has player.wasm and a .zip"
    out=$(runtimes/player-linux-x86_64 --headless 2>&1); said "a bare runtime says what it is" 'no game packed'
    out=$($GE --export linux tests/carts/runtime_error "$EX" 2>&1)
    out=$("$EX/runtime_error-linux-x86_64" --headless --frames 20 2>&1); said "game error reaches the player" 'runtime error:'
    out=$($GE --headless --frames 5 --exec "load hello" --exec "export $EX/hello.zip" 2>&1)
    out=$(runtimes/player-linux-x86_64 --headless --frames 20 --cart "$EX/hello.zip" 2>&1) && ok || bad "player --cart" "$out"
    grep -q 'cartName + ".zip"' "$EX/seedling-web/index.html" && ok || bad "the web game unpacks a .zip"
    out=$($GE --headless --frames 5 --exec "load hello" --exec "export web $EX/sh" 2>&1); said "shell EXPORT WEB" 'hello-web.zip'
    ls "${TMPDIR:-/tmp}"/gooberengine-* >/dev/null 2>&1 && bad "the player leaves its unpack folder behind" || ok
    if [ -n "$GE_TEST_WINE" ] && command -v wine >/dev/null; then   # slow: GE_TEST_WINE=1 make test
        WINEDEBUG=-all wine "$EX/seedling-windows.exe" --headless --frames 60 --shot "$EX/wine.png" >/dev/null 2>&1
        cmp -s "$EX/wine.png" "$EX/engine.png" && ok || bad "the windows game (under wine) draws what the engine draws"
    fi
else
    echo "(skipping most export tests: no runtimes/ - run make runtimes)"
fi

# ---- the untitled cart GooberEngine boots into ----
UT=$PWD/build/ucarts; rm -rf "$UT" && mkdir -p "$UT"
ut() { out=$(GOOBERENGINE_CARTS=$UT $GE --headless --frames 300 --type "$1" 2>&1); }
ut 'info{enter}';                               said "boots untitled" 'untitled: not saved'
ut 'edit{enter}{ctrl+end}{enter}x = 1{ctrl+s}';        said "untitled ctrl+s" 'type SAVE name in the shell'
[ -z "$(ls "$UT")" ] && ok || bad "the untitled cart wrote to the carts folder" "$(ls "$UT")"
ut 'edit{enter}{ctrl+end}{enter}print(1){esc}save keepme{enter}'; said "SAVE name" 'saved as'
grep -qxF 'print(1)' "$UT/keepme/main.gb" && ok || bad "SAVE name: main.gb lacks the edit" "$(cat "$UT/keepme/main.gb" 2>&1)"
grep -qxF 'title = keepme' "$UT/keepme/header.txt" && ok || bad "SAVE name: header.txt title" "$(cat "$UT/keepme/header.txt" 2>&1)"
ut 'save keepme{enter}';                        said "SAVE name taken" "overwrite it? (Y/N)"
ut 'edit{enter}{ctrl+end}{enter}print(2){esc}save keepme{enter}n'; said "SAVE taken, N" "not saved"
grep -qxF 'print(2)' "$UT/keepme/main.gb" && bad "SAVE taken, N: overwrote anyway" || ok
echo stale > "$UT/keepme/stale.txt"
ut 'edit{enter}{ctrl+end}{enter}print(3){esc}save keepme{enter}y'; said "SAVE taken, Y" 'saved as'
grep -qxF 'print(3)' "$UT/keepme/main.gb" && ok || bad "SAVE taken, Y: main.gb lacks the edit" "$(cat "$UT/keepme/main.gb" 2>&1)"
[ ! -e "$UT/keepme/stale.txt" ] && ok || bad "SAVE taken, Y: the old cart's files linger"
ut 'save{enter}';                               said "SAVE alone" 'saved as ucarts/untitled'
ut 'save{enter}y';                              said "SAVE alone, taken" 'overwrite it? (Y/N)'; said "SAVE alone, Y" 'saved as ucarts/untitled'
ut 'edit{enter}x{esc}load keepme{enter}';              said "untitled edits ask" 'discard them? (Y/N)'
ut 'load keepme{enter}edit{enter}{ctrl+end}{enter}print(4){esc}quit{enter}';  said "QUIT with edits asks" 'save changes? (Y/N)'
ut 'load keepme{enter}edit{enter}{ctrl+end}{enter}print(4){esc}quit{enter}n'
grep -qxF 'print(4)' "$UT/keepme/main.gb" && bad "QUIT, N: saved anyway" || ok
ut 'load keepme{enter}edit{enter}{ctrl+end}{enter}print(5){esc}quit{enter}{esc}info{enter}'; said "QUIT, Esc stays" 'still here'
grep -qxF 'print(5)' "$UT/keepme/main.gb" && bad "QUIT, Esc: saved anyway" || ok
ut 'load keepme{enter}edit{enter}{ctrl+end}{enter}print(6){esc}quit{enter}y'
grep -qxF 'print(6)' "$UT/keepme/main.gb" && ok || bad "QUIT, Y: main.gb lacks the edit" "$out$(cat "$UT/keepme/main.gb" 2>&1)"
ut 'edit{enter}x{esc}quit{enter}y';                    said "untitled QUIT, Y" 'not saved: still here'
ls "${TMPDIR:-/tmp}"/gooberengine-untitled-* >/dev/null 2>&1 && bad "the untitled cart's scratch folder is left behind" || ok

# the BBS: a server in build/bbs, and engines calling it with their own settings and carts folders
BBSD=$PWD/build/bbs BC=$PWD/build/bbs-carts BBSPORT=6498
rm -rf "$BBSD" "$BC" && mkdir -p "$BC" && cp -r carts/hello "$BC/"
$GE --bbs-server "$BBSD" $BBSPORT > build/bbs_server.out 2>&1 &
bbs_pid=$!
sleep 0.3
W='{wait}{wait}{wait}{wait}{wait}'
bbs() {  # bbs <settings file> <script> [--exec ...]: one call, output in $out
    s=$1 k=$2; shift 2
    out=$(GOOBERENGINE_SETTINGS=$PWD/build/$s GOOBERENGINE_CARTS=$BC $GE --headless --frames 120 "$@" --exec "bbs 127.0.0.1:$BBSPORT" --type "$k" 2>&1)
}
rm -f build/bbs-a.txt build/bbs-b.txt
[ -f "$BBSD/bbs.txt" ] && [ -d "$BBSD/boards/general" ] && ok || bad "bbs server: no starting folder" "$(cat build/bbs_server.out)"
bbs bbs-a.txt "alice{enter}$W";                           said "bbs: handle, then connected" "[bbs] connected to gooberengine bbs as alice"
grep -qxF 'bbs_handle = alice' build/bbs-a.txt && ok || bad "bbs: handle not kept" "$(cat build/bbs-a.txt)"
bbs bbs-a.txt "$W{enter}${W}nhello{tab}first post{ctrl+s}$W"; said "bbs: post" "[bbs] posted on general"
grep -qF 'subject = hello' "$BBSD/boards/general/000001.txt" && ok || bad "bbs: post not on disk"
bbs bbs-a.txt "$W{enter}${W}n{ctrl+s}$W";                 said "bbs: empty post refused" "a post needs a subject"
bbs bbs-a.txt "${W}f${W}uy$W" --exec "load hello";        said "bbs: upload" "[bbs] uploaded hello"
[ -f "$BBSD/files/hello.zip" ] && grep -qxF 'uploader = alice' "$BBSD/files/hello.txt" && ok || bad "bbs: upload not on disk"
bbs bbs-a.txt "${W}f${W}u$W";                             said "bbs: untitled upload refused" "untitled cart: SAVE name first"
printf 'bbs_handle = bob\n' > build/bbs-b.txt
bbs bbs-b.txt "${W}f${W}uy$W" --exec "load hello";        said "bbs: someone else's name refused" "'hello' is alice's"
bbs bbs-b.txt "${W}f${W}d$W";                             said "bbs: get beside your copy" "in the carts folder as hello-2"
[ -f "$BC/hello-2/main.gb" ] && ok || bad "bbs: hello-2 not unpacked"
bbs bbs-b.txt "${W}f${W}{enter}$W";                       said "bbs: get and load" "loaded Hello, Goober"
grep -qxF 'downloads = 2' "$BBSD/files/hello.txt" && ok || bad "bbs: downloads not counted" "$(cat "$BBSD/files/hello.txt")"
rm -f build/bbs-none.txt   # no handle yet: the handle screen comes first, so nothing goes out on the network
out=$(GOOBERENGINE_SETTINGS=$PWD/build/bbs-none.txt $GE --headless --frames 5 --exec bbs 2>&1); said "bbs: no address calls goobersoft's" "calling bbs.goobersoft.com"
out=$(GOOBERENGINE_SETTINGS=$PWD/build/bbs-a.txt $GE --headless --frames 30 --exec "bbs 127.0.0.1:1" 2>&1); said "bbs: nobody there" "did not answer"
# passwords: alice claims her handle, then only her password (or the key made from it) is alice
bbs bbs-a.txt "${W}h{tab}hunter22{enter}$W";               said "bbs: claim a handle" "the handle is yours here now"
grep -qx 'bbs_key = [0-9a-f]\{64\}' build/bbs-a.txt && ok || bad "bbs: key not kept" "$(cat build/bbs-a.txt)"
[ -f "$BBSD/users/alice.txt" ] && ! grep -rqF hunter22 "$BBSD" build/bbs-a.txt && ok || bad "bbs: no claim on disk, or the password is there"
bbs bbs-a.txt "$W";                                        said "bbs: the owner calls again" "connected to gooberengine bbs as alice"
printf '%s' "$out" | grep -qF "no password" && bad "bbs: owner called as unclaimed" "$out" || ok
printf 'bbs_handle = alice\n' > build/bbs-c.txt
bbs bbs-c.txt "$W";                                        said "bbs: claimed handle needs its password" "alice is claimed"
bbs bbs-c.txt "${W}wrong{enter}$W";                        said "bbs: wrong password" "wrong password for alice"
grep -q bbs_key build/bbs-c.txt && bad "bbs: a refused key was kept" "$(cat build/bbs-c.txt)" || ok
bbs bbs-c.txt "${W}hunter22{enter}$W";                     said "bbs: right password" "connected to gooberengine bbs as alice"
bbs bbs-c.txt "${W}f${W}uy$W" --exec "load hello";         said "bbs: owner updates the upload" "[bbs] uploaded hello"
bbs bbs-a.txt "${W}h{tab}newpass{enter}$W";                said "bbs: change the password" "password changed for alice"
bbs bbs-c.txt "$W";                                        said "bbs: the old password stops working" "wrong password for alice"
printf 'bbs_handle = bob\n' > build/bbs-b.txt
bbs bbs-b.txt "${W}h{tab}{tab}$(printf '{bs}%.0s' 1 2 3)alice{enter}$W"; said "bbs: taking a claimed handle mid-call" "alice is claimed"
kill $bbs_pid 2>/dev/null; wait $bbs_pid 2>/dev/null
grep -qF 'alice uploaded hello' build/bbs_server.out && ok || bad "bbs server: no log" "$(cat build/bbs_server.out)"
grep -qF 'alice changed the password' build/bbs_server.out && grep -qF 'gave the wrong password for alice' build/bbs_server.out && ok || bad "bbs server: passwords not logged" "$(cat build/bbs_server.out)"

# the last project opens at launch; an untitled one with work in it is kept beside settings.txt
RS=$PWD/build/reopen && rm -rf "$RS" && mkdir -p "$RS/carts"
reopen() { out=$(GOOBERENGINE_REOPEN=1 GOOBERENGINE_SETTINGS=$RS/settings.txt GOOBERENGINE_CARTS=$RS/carts $GE --headless --frames 40 --type "$1" 2>&1); }
reopen '{esc}print 4242{enter}'
grep -qx 'last_cart = untitled' "$RS/settings.txt" && grep -q 4242 "$RS/untitled/main.gb" && ok || bad "reopen: untitled work kept at quit" "$(cat "$RS/settings.txt")"
reopen '';                       said "reopen: untitled comes back" 'your untitled cart, as you left it'
reopen 'load hello{enter}';      said "reopen: LOAD asks before dropping it" 'unsaved changes in the untitled cart'
reopen 'save keepme{enter}';     said "reopen: SAVE name keeps it" 'saved as carts/keepme'
[ ! -d "$RS/untitled" ] && grep -q 4242 "$RS/carts/keepme/main.gb" && ok || bad "reopen: the kept copy outlived SAVE name" "$(ls "$RS")"
reopen '';                       said "reopen: a named cart opens" 'loaded keepme'
out=$(GOOBERENGINE_SETTINGS=$RS/settings.txt GOOBERENGINE_CARTS=$RS/carts $GE --headless --frames 10 2>&1)
printf '%s' "$out" | grep -qF 'loaded keepme' && bad "reopen: headless opened the last cart" "$out" || ok

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
