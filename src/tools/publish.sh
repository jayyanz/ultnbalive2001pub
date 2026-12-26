#!/bin/sh
# Public snapshot of a release: the files on the allow list, as they are in the given commit, checked for
# personal details and for anything that must never be public. Nothing is pushed or published by this script;
# the project owner publishes the snapshot.
# Usage: src/tools/publish.sh <commit> <empty output folder>
set -e
REV=${1:?commit}; OUT=${2:?output folder}
ALLOW="LICENSE README.md CONTRIBUTING.md .gitignore docs/release-notes.md media/screenshots src"
ALLOW=$(for p in $ALLOW; do git cat-file -e "$REV:$p" 2>/dev/null && echo "$p"; done)
[ -z "$(ls -A "$OUT" 2>/dev/null)" ] || { echo "publish: $OUT is not empty"; exit 1; }
mkdir -p "$OUT"
git archive "$REV" $ALLOW | tar -x -C "$OUT"
bad=0
# 1. never public: built files, game formats, logs (the standard screenshots are .jpg)
# (the one built file that is allowed is SDL3.dll, third-party, with its licence beside it)
if find "$OUT" -type f | grep -v '/src/third_party/SDL3\.dll$' | grep -iE '\.(exe|dll|zip|bmp|fsh|viv|dbf|cdx|asf|bnk|mad|lay|dat|hdr|wav|dmp|log)$'; then echo "publish: files above must not be public"; bad=1; fi
# 2. personal details: names, machine names, drive and network paths
# src/third_party holds others' files as they are (the controller database names an ASUS ROG pad): not scanned.
# The shared kit (src/kit) names the template's repository, jayyanz/ulttemplate, a public repository path: that one line is
# allowed until the template words it without the account (the kit is only ever changed in the template).
if grep -rInE -i --exclude=publish.sh --exclude-dir=third_party 'jayyanz|jay-pc|\bally\b|spoonnas|[A-Z]:\\_Development|\bjason\b|\brog\b|claude\.ai' "$OUT" | grep -vE '/src/kit/[^:]+:[0-9]+:.*Kept in jayyanz/ulttemplate;'; then echo "publish: personal details above"; bad=1; fi
# 3. private documents must not be in the snapshot (references to them from the source are allowed)
if [ -n "$(ls "$OUT/docs" | grep -vE '^(release-notes.md|screenshots)$')" ]; then echo "publish: private documents in the snapshot"; bad=1; fi
[ $bad = 0 ] || exit 1
echo "publish: $(find "$OUT" -type f | wc -l) files from $(git rev-parse --short "$REV"), checks passed"
