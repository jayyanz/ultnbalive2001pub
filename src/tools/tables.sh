#!/bin/sh
# Import and export tables of built files, one line per function, for comparing a build with the last
# release (README "C++ rules": imports must not grow, exports must not change).
#   tables.sh <file>...            print "<file> import <DLL> <function>" and "<file> export <name>" lines
#   tables.sh -d <old folder> <new folder>   compare every .exe and .dll of the same name in two folders
set -e
OD=i686-w64-mingw32-objdump
tables() {
    # its own variable names: a shell function shares the caller's variables, and the comparison
    # below loops over f and n (the first version reused them and compared the old file with itself)
    for t_file in "$@"; do
        t_name=$(basename "$t_file")
        $OD -p "$t_file" | awk -v n="$t_name" '
            /^The Import Tables/ { s = "i"; next }
            /^The Export Tables/ { s = "e"; next }
            /^The Function Table|^PE File Base Relocations|^The Resource|^There is a debug/ { s = ""; next }
            s == "i" && /DLL Name:/ { d = toupper($3); next }
            s == "i" && $1 ~ /^[0-9a-f]+$/ && NF >= 3 && $NF !~ /^[0-9a-f]{8}$/ { print n, "import", d, $NF; next }
            s == "e" && /^\[Ordinal\/Name Pointer\] Table/ { x = 1; next }
            s == "e" && x && /^\t\[/ { print n, "export", $NF }
        ' | sort
    done
}
if [ "$1" = "-d" ]; then
    R=0
    for f in "$3"/*.exe "$3"/*.dll; do
        [ -f "$f" ] || continue
        n=$(basename "$f")
        [ -f "$2/$n" ] || { echo "NEW   $n (no file of that name in $2)"; continue; }
        tables "$2/$n" > /tmp/tables_old.$$; tables "$f" > /tmp/tables_new.$$
        if cmp -s /tmp/tables_old.$$ /tmp/tables_new.$$; then
            echo "SAME  $n ($(grep -c ' import ' /tmp/tables_new.$$) imports, $(grep -c ' export ' /tmp/tables_new.$$) exports)"
        else
            echo "DIFF  $n"; diff /tmp/tables_old.$$ /tmp/tables_new.$$ | grep '^[<>]' || true; R=1
        fi
        rm -f /tmp/tables_old.$$ /tmp/tables_new.$$
    done
    exit $R
fi
tables "$@"
