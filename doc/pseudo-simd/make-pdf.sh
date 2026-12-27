#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Milan Malich
# make-pdf.sh -- doc/pseudo-simd.md -> doc/pseudo-simd.pdf
# Needs pandoc and Chrome or Chromium (CHROME=chromium sh make-pdf.sh).
set -e
cd "$(dirname "$0")"
out=$(cd ../.. && pwd)/build/pdf
mkdir -p "$out"

# Links to files of the repository have to work outside of it.
echo '<base href="https://github.com/kulichbulich/mips-pseudo-simd/blob/main/doc/">' > "$out/head.html"
pandoc -f gfm -t html5 -s --embed-resources --css print.css -H "$out/head.html" \
  --metadata pagetitle="Pseudo-SIMD on MIPS N32" --metadata lang=en ../pseudo-simd.md -o "$out/doc.html"

# The table of all operations is the only one that may be split.
python3 - "$out/doc.html" <<'P'
import sys
s = open(sys.argv[1], encoding="utf-8").read()
i = s.rindex("<table", 0, s.index("SSE2 name"))
open(sys.argv[1], "w", encoding="utf-8").write(s[:i] + '<table class="long"' + s[i + 6:])
P

"${CHROME:-google-chrome}" --headless=new --no-sandbox --disable-gpu --no-pdf-header-footer \
  --generate-pdf-document-outline --print-to-pdf="$out/doc.pdf" "file://$out/doc.html" > "$out/chrome.log" 2>&1
cp "$out/doc.pdf" ../pseudo-simd.pdf
echo "doc/pseudo-simd.pdf written"
