#!/bin/sh
# Run this to generate all the initial makefiles, etc.
# Additional options go to configure.

echo "Rebuilding ./configure with autoreconf..."
if [ ! -d "include" ]; then
  mkdir "include"
fi
if ! autoreconf -f -i; then
  echo "autoreconf failed" >&2
  exit 1
fi

./configure --enable-maintainer-mode "$@"
