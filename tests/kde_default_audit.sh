#!/bin/bash
# Auditoría de integración de Archivos como gestor de archivos por defecto de KDE.
# Verifica lo que KDE/XDG espera de Dolphin: .desktop válido, asociación
# inode/directory, xdg-open, interfaz D-Bus org.freedesktop.FileManager1
# (ShowFolders/ShowItems/ShowItemProperties/SortOrderForUrl), activación por
# .service de usuario, argumentos %U/file:///trash:/ y --select.
#
# Uso: tests/kde_default_audit.sh [--allow-not-default]
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="$ROOT/build/archivos"
DESKTOP_SRC="$ROOT/resources/org.rexx.archivos.desktop"
DBUS_SRC="$ROOT/resources/org.freedesktop.FileManager1.service"
DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
INST_DESKTOP="$DATA_HOME/applications/org.rexx.archivos.desktop"
INST_DBUS="$DATA_HOME/dbus-1/services/org.freedesktop.FileManager1.service"
ALLOW_NOT_DEFAULT=0
[ "${1:-}" = "--allow-not-default" ] && ALLOW_NOT_DEFAULT=1

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf '  [OK]   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf '  [FAIL] %s\n' "$1"; }
check() { # check <desc> <cmd...>
    local desc="$1"; shift
    if "$@" >/dev/null 2>&1; then ok "$desc"; else bad "$desc"; fi
}

TMP="$(mktemp -d "${TMPDIR:-/tmp}/kde-audit-XXXXXX")"
cleanup() {
    # Matar sólo instancias de prueba lanzadas con rutas dentro de $TMP
    for p in /proc/[0-9]*; do
        pid="${p#/proc/}"
        [ -r "$p/cmdline" ] || continue
        cmd="$(tr '\0' ' ' < "$p/cmdline" 2>/dev/null)"
        case "$cmd" in
            *"$TMP"*) kill "$pid" 2>/dev/null ;;
        esac
    done
    rm -rf "$TMP" 2>/dev/null || true
}
trap cleanup EXIT

printf '== Archivos: auditoría gestor de archivos por defecto KDE ==\n'
printf 'Raíz: %s\n' "$ROOT"

printf '\n-- 1. Binarios y recursos\n'
check "binario principal ejecutable" test -x "$BIN"
check "helper de transferencias ejecutable" test -x "$ROOT/build/archivos-transfer"
check "helper UDF ejecutable" test -x "$ROOT/build/archivos-udffuse"
check "desktop entry en el repo" test -f "$DESKTOP_SRC"
check "servicio D-Bus en el repo" test -f "$DBUS_SRC"

printf '\n-- 2. Desktop entry (mismos requisitos que Dolphin)\n'
if desktop-file-validate "$DESKTOP_SRC" >"$TMP/dfv.log" 2>&1; then
    ok "desktop-file-validate sin errores"
else
    bad "desktop-file-validate falló: $(head -1 "$TMP/dfv.log")"
fi
if [ ! -s "$TMP/dfv.log" ]; then ok "desktop-file-validate sin warnings"; else
    if [ "$(grep -c . "$TMP/dfv.log" 2>/dev/null || true)" = "0" ]; then ok "desktop-file-validate sin warnings"; else bad "desktop-file-validate con warnings"; fi
fi
get_key() { grep -m1 "^$1=" "$DESKTOP_SRC" | cut -d= -f2-; }
check "Type=Application" test "$(get_key Type)" = "Application"
check "Icon=org.rexx.archivos (ícono propio)" test "$(get_key Icon)" = "org.rexx.archivos"
exec_line="$(get_key Exec)"
case "$exec_line" in *"%U"*|*"%u"*) ok "Exec acepta URLs (%U/%u)";; *) bad "Exec no incluye %U/%u";; esac
case "$exec_line" in *"archivos"*) ok "plantilla Exec usa el nombre archivos";; *) bad "plantilla Exec no usa archivos";; esac
check "MimeType incluye inode/directory" bash -c "grep -q '^MimeType=.*inode/directory' '$DESKTOP_SRC'"
check "Terminal=false" test "$(get_key Terminal)" = "false"
case "$(get_key Categories)" in *FileManager*) ok "Categories incluye FileManager";; *) bad "Categories sin FileManager";; esac
case "$(get_key Categories)" in *FileTools*) ok "Categories incluye FileTools";; *) bad "Categories sin FileTools";; esac
check "InitialPreference presente" bash -c "grep -q '^InitialPreference=[0-9]' '$DESKTOP_SRC'"
check "StartupNotify=true" test "$(get_key StartupNotify)" = "true"
check "StartupWMClass=archivos" test "$(get_key StartupWMClass)" = "archivos"
check "GenericName presente" test -n "$(get_key GenericName)"
check "Keywords presente" test -n "$(get_key Keywords)"

printf '\n-- 3. Instalación en el usuario\n'
if [ -f "$INST_DESKTOP" ]; then
    ok "desktop entry instalado en $INST_DESKTOP"
    if desktop-file-validate "$INST_DESKTOP" >/dev/null 2>&1; then ok "desktop instalado válido"; else bad "desktop instalado inválido"; fi
    if grep -q "^Exec=$BIN " "$INST_DESKTOP"; then ok "desktop instalado apunta a $BIN"; else bad "desktop instalado no apunta a $BIN"; fi
else
    bad "falta $INST_DESKTOP"
fi
if [ -f "$INST_DBUS" ]; then
    ok "servicio D-Bus de usuario instalado"
    if grep -q "^Exec=$BIN --daemon" "$INST_DBUS"; then ok "servicio D-Bus lanza $BIN --daemon"; else bad "servicio D-Bus no lanza $BIN --daemon"; fi
else
    bad "falta $INST_DBUS"
fi
ICON_PREFIX="$HOME/.local/share/icons/hicolor"
check "ícono SVG propio instalado" test -f "$ICON_PREFIX/scalable/apps/org.rexx.archivos.svg"
check "ícono PNG 256 instalado" test -f "$ICON_PREFIX/256x256/apps/org.rexx.archivos.png"
check "ícono PNG 128 instalado" test -f "$ICON_PREFIX/128x128/apps/org.rexx.archivos.png"
UNIT_SRC="$ROOT/resources/plasma-dolphin.service"
UNIT_INST="$HOME/.config/systemd/user/plasma-dolphin.service"
check "override systemd de usuario en el repo" test -f "$UNIT_SRC"
if [ -f "$UNIT_INST" ]; then
    ok "override systemd de usuario instalado"
    if grep -q "^ExecStart=$BIN --daemon" "$UNIT_INST"; then ok "plasma-dolphin.service lanza $BIN --daemon (dbus-broker/KDE)"; else bad "plasma-dolphin.service no lanza $BIN --daemon"; fi
else
    bad "falta $UNIT_INST"
fi

printf '\n-- 4. Asociación MIME por defecto (inode/directory)\n'
DEF="$(xdg-mime query default inode/directory 2>/dev/null || true)"
if [ "$DEF" = "org.rexx.archivos.desktop" ]; then
    ok "xdg-mime default inode/directory = $DEF"
elif [ "$ALLOW_NOT_DEFAULT" = "1" ]; then
    printf '  [SKIP] xdg-mime default inode/directory = %s (aún no es default; se permite con --allow-not-default)\n' "${DEF:-vacío}"
else
    bad "xdg-mime default inode/directory = ${DEF:-vacío} (se esperaba org.rexx.archivos.desktop)"
fi
if gio mime inode/directory 2>/dev/null | head -1 | grep -q "org.rexx.archivos.desktop"; then
    ok "gio mime inode/directory reconoce a Archivos como predeterminado"
elif [ "$ALLOW_NOT_DEFAULT" = "1" ]; then
    printf '  [SKIP] gio mime todavía no marca a Archivos como predeterminado\n'
else
    bad "gio mime inode/directory no marca a Archivos como predeterminado"
fi
if gio mime inode/directory 2>/dev/null | grep -q "org.rexx.archivos.desktop"; then
    ok "Archivos registrado para inode/directory (update-desktop-database)"
else
    bad "Archivos no aparece registrado para inode/directory"
fi

printf '\n-- 5. CLI, URLs y --select (offscreen, config aislada)\n'
mkdir -p "$TMP/cfg" "$TMP/folder/sub" "$TMP/other"
echo uno > "$TMP/folder/uno.txt"
echo dos > "$TMP/folder/dos.txt"
echo tres > "$TMP/folder/sub/tres.txt"
mkdir -p "$TMP/cfg/rexx"
run_shot() { # run_shot <out.png> <args...>
    local out="$1"; shift
    XDG_CONFIG_HOME="$TMP/cfg" env -u WAYLAND_DISPLAY -u DISPLAY QT_QPA_PLATFORM=offscreen \
        timeout 20 "$BIN" --theme dark --screenshot "$out" "$@" >/dev/null 2>&1
}
if run_shot "$TMP/s1.png" "$TMP/folder" && [ -s "$TMP/s1.png" ]; then ok "abre carpeta local por argumento"; else bad "no abrió carpeta local"; fi
if run_shot "$TMP/s2.png" "file://$TMP/folder" && [ -s "$TMP/s2.png" ]; then ok "abre URL file://"; else bad "no abrió URL file://"; fi
if run_shot "$TMP/s3.png" --select "$TMP/folder/uno.txt" "$TMP/folder/dos.txt" && [ -s "$TMP/s3.png" ]; then ok "--select archivo1 archivo2"; else bad "--select falló"; fi
if run_shot "$TMP/s4.png" "trash:/" && [ -s "$TMP/s4.png" ]; then ok "abre URL trash:/ (Papelera)"; else bad "no abrió trash:/"; fi
if run_shot "$TMP/s5.png" "$TMP/folder" "$TMP/other" && [ -s "$TMP/s5.png" ]; then ok "acepta múltiples argumentos %U"; else bad "múltiples argumentos falló"; fi

printf '\n-- 6. xdg-open (KDE) usa Archivos para inode/directory\n'
mkdir -p "$TMP/xdg/cfg" "$TMP/xdg/data/applications" "$TMP/xdg/home"
printf '[Default Applications]\ninode/directory=org.rexx.archivos.desktop\n' > "$TMP/xdg/cfg/mimeapps.list"
sed "s#^Exec=archivos #Exec=$BIN #" "$DESKTOP_SRC" > "$TMP/xdg/data/applications/org.rexx.archivos.desktop"
update-desktop-database "$TMP/xdg/data/applications" >/dev/null 2>&1 || true
(
    env -u WAYLAND_DISPLAY -u DISPLAY QT_QPA_PLATFORM=offscreen HOME="$TMP/xdg/home" \
        XDG_CONFIG_HOME="$TMP/xdg/cfg" XDG_DATA_HOME="$TMP/xdg/data" \
        XDG_CURRENT_DESKTOP=KDE KDE_FULL_SESSION=true \
        timeout 8 xdg-open "$TMP/folder" >/dev/null 2>&1
) &
XDG_PID=$!
SPAWNED=""
for i in $(seq 1 40); do
    SPAWNED="$(grep -l "$TMP/folder" /proc/[0-9]*/cmdline 2>/dev/null | sed 's#/proc/##; s#/cmdline##' | while read -r pid; do
        [ "$(readlink "/proc/$pid/exe" 2>/dev/null)" = "$BIN" ] && echo "$pid"
    done | head -1)"
    [ -n "$SPAWNED" ] && break
    sleep 0.1
done
wait "$XDG_PID" 2>/dev/null || true
if [ -n "$SPAWNED" ]; then
    ok "xdg-open lanzó Archivos con la carpeta (pid $SPAWNED)"
    kill "$SPAWNED" 2>/dev/null || true
else
    bad "xdg-open no lanzó Archivos"
fi

printf '\n-- 7. D-Bus org.freedesktop.FileManager1 (daemon directo, bus aislado)\n'
cat > "$TMP/dbus_direct.sh" <<EOF
#!/bin/bash
export QT_QPA_PLATFORM=offscreen XDG_CONFIG_HOME="$TMP/cfg"
"$BIN" --daemon >"$TMP/daemon.log" 2>&1 &
DPID=\$!
for i in \$(seq 1 60); do
    if gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
        --method org.freedesktop.DBus.GetNameOwner org.freedesktop.FileManager1 >/dev/null 2>&1; then break; fi
    sleep 0.1
done
OWNER=\$(gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
    --method org.freedesktop.DBus.GetNameOwner org.freedesktop.FileManager1 2>&1)
echo "owner=\$OWNER"
OWNERPID=\$(busctl --user status "\$(echo "\$OWNER" | sed -E "s/^\('([^']+)',\)$/\1/")" 2>/dev/null | awk -F= '/^PID=/{print \$2}')
echo "ownerpid=\$OWNERPID"
gdbus introspect --session --dest org.freedesktop.FileManager1 --object-path /org/freedesktop/FileManager1 >"$TMP/introspect.txt" 2>/dev/null
timeout 5 gdbus call --session --dest org.freedesktop.FileManager1 --object-path /org/freedesktop/FileManager1 \
    --method org.freedesktop.FileManager1.ShowFolders "['file://$TMP/folder']" "" >/dev/null 2>&1; echo "showfolders=\$?"
timeout 5 gdbus call --session --dest org.freedesktop.FileManager1 --object-path /org/freedesktop/FileManager1 \
    --method org.freedesktop.FileManager1.ShowItems "['file://$TMP/folder/uno.txt']" "" >/dev/null 2>&1; echo "showitems=\$?"
timeout 5 gdbus call --session --dest org.freedesktop.FileManager1 --object-path /org/freedesktop/FileManager1 \
    --method org.freedesktop.FileManager1.ShowItemProperties "['file://$TMP/folder/uno.txt']" "" >/dev/null 2>&1; echo "showprops=\$?"
SORT=\$(timeout 5 gdbus call --session --dest org.freedesktop.FileManager1 --object-path /org/freedesktop/FileManager1 \
    --method org.freedesktop.FileManager1.SortOrderForUrl "file://$TMP/folder" 2>/dev/null)
echo "sort=\$SORT"
sleep 0.3
kill -0 "\$DPID" 2>/dev/null && echo "alive=1" || echo "alive=0"
echo "dpid=\$DPID"
kill "\$DPID" 2>/dev/null
EOF
chmod +x "$TMP/dbus_direct.sh"
timeout 25 dbus-run-session -- "$TMP/dbus_direct.sh" >"$TMP/dbus_direct.out" 2>&1
DPID_OUT="$(sed -n 's/^dpid=//p' "$TMP/dbus_direct.out")"
OWNER_OUT="$(sed -n 's/^owner=//p' "$TMP/dbus_direct.out")"
OWNERPID_OUT="$(sed -n 's/^ownerpid=//p' "$TMP/dbus_direct.out")"
if [ -n "$OWNER_OUT" ] && [ -n "$OWNERPID_OUT" ] && [ "$OWNERPID_OUT" = "$DPID_OUT" ]; then
    ok "daemon registra org.freedesktop.FileManager1 (owner :1.x pid $OWNERPID_OUT)"
else
    bad "daemon no quedó dueño de org.freedesktop.FileManager1 ($OWNER_OUT / pid $OWNERPID_OUT vs $DPID_OUT)"
fi
if grep -q "interface org.freedesktop.FileManager1" "$TMP/introspect.txt" 2>/dev/null; then ok "introspección D-Bus expone org.freedesktop.FileManager1"; else bad "introspección sin interfaz FileManager1"; fi
for m in ShowFolders ShowItems ShowItemProperties SortOrderForUrl; do
    if grep -q " $m(" "$TMP/introspect.txt" 2>/dev/null; then ok "método D-Bus $m presente"; else bad "falta método D-Bus $m"; fi
done
INTRO_FLAT="$(tr '\n' ' ' < "$TMP/introspect.txt" 2>/dev/null | tr -s ' ')"
if printf '%s' "$INTRO_FLAT" | grep -qF "ShowFolders(in as uriList, in s startUpId)"; then ok "firma ShowFolders(as, s)"; else bad "firma ShowFolders incorrecta"; fi
if printf '%s' "$INTRO_FLAT" | grep -qF "ShowItems(in as uriList, in s startUpId)"; then ok "firma ShowItems(as, s)"; else bad "firma ShowItems incorrecta"; fi
if printf '%s' "$INTRO_FLAT" | grep -qF "ShowItemProperties(in as uriList, in s startUpId)"; then ok "firma ShowItemProperties(as, s)"; else bad "firma ShowItemProperties incorrecta"; fi
if printf '%s' "$INTRO_FLAT" | grep -qF "SortOrderForUrl(in s url, out s role, out s order)"; then ok "firma SortOrderForUrl(s) -> (s, s)"; else bad "firma SortOrderForUrl incorrecta"; fi
for k in showfolders showitems showprops; do
    v="$(sed -n "s/^$k=//p" "$TMP/dbus_direct.out")"
    if [ "$v" = "0" ]; then ok "llamada D-Bus $k responde OK"; else bad "llamada D-Bus $k falló (rc=${v:-?})"; fi
done
SORT_OUT="$(sed -n 's/^sort=//p' "$TMP/dbus_direct.out")"
case "$SORT_OUT" in *"ascending"*|*"descending"*) ok "SortOrderForUrl devuelve ($SORT_OUT)";; *) bad "SortOrderForUrl respuesta inesperada: $SORT_OUT";; esac
if [ "$(sed -n 's/^alive=//p' "$TMP/dbus_direct.out")" = "1" ]; then ok "daemon sigue vivo tras las llamadas"; else bad "daemon terminó tras las llamadas"; fi

printf '\n-- 8. Activación D-Bus con .service de usuario (preferencia sobre Dolphin)\n'
mkdir -p "$TMP/act/data/dbus-1/services" "$TMP/act/cfg"
sed "s#^Exec=archivos #Exec=$BIN #" "$DBUS_SRC" > "$TMP/act/data/dbus-1/services/org.freedesktop.FileManager1.service"
cat > "$TMP/dbus_activate.sh" <<EOF
#!/bin/bash
export QT_QPA_PLATFORM=offscreen XDG_CONFIG_HOME="$TMP/act/cfg" XDG_DATA_HOME="$TMP/act/data"
timeout 10 gdbus call --session --dest org.freedesktop.FileManager1 --object-path /org/freedesktop/FileManager1 \
    --method org.freedesktop.FileManager1.ShowFolders "['file://$TMP/folder']" "" >/dev/null 2>&1
echo "call=\$?"
sleep 0.4
OWNER=\$(gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
    --method org.freedesktop.DBus.GetNameOwner org.freedesktop.FileManager1 2>&1 | sed -E "s/^\('([^']+)',\)$/\1/")
PID=\$(busctl --user status "\$OWNER" 2>/dev/null | awk -F= '/^PID=/{print \$2}')
echo "pid=\$PID"
tr '\0' ' ' < "/proc/\$PID/cmdline" 2>/dev/null > "$TMP/act/cmdline.txt"
kill "\$PID" 2>/dev/null
EOF
chmod +x "$TMP/dbus_activate.sh"
env XDG_DATA_HOME="$TMP/act/data" timeout 25 dbus-run-session -- "$TMP/dbus_activate.sh" >"$TMP/dbus_activate.out" 2>&1
if [ "$(sed -n 's/^call=//p' "$TMP/dbus_activate.out")" = "0" ]; then ok "activación D-Bus ShowFolders responde OK"; else bad "activación D-Bus falló"; fi
ACT_CMD="$(cat "$TMP/act/cmdline.txt" 2>/dev/null)"
case "$ACT_CMD" in
    *"$BIN --daemon"*) ok "D-Bus activó Archivos --daemon ($ACT_CMD)";;
    *dolphin*) bad "D-Bus activó Dolphin en vez de Archivos ($ACT_CMD)";;
    *) bad "activación D-Bus inesperada: ${ACT_CMD:-vacío}";;
esac

printf '\n== RESUMEN: %d OK, %d fallos ==\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
