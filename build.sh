#!/bin/bash
# build.sh — build QttTop
# Art2Dec SoftLab, 2026
# MIT License

set -e

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m'

echo -e "${BLUE}Building QttTop...${NC}"

ARCH=$(uname -m)
SRC="qttop.cpp"
OUT="qttop"

# Detect Qt6 or Qt5
if pkg-config --exists Qt6Widgets 2>/dev/null; then
    QT_PKG="Qt6Widgets Qt6Core Qt6Gui"
    echo -e "${YELLOW}Using Qt6${NC}"
elif pkg-config --exists Qt5Widgets 2>/dev/null; then
    QT_PKG="Qt5Widgets Qt5Core Qt5Gui"
    echo -e "${YELLOW}Using Qt5 (fallback)${NC}"
else
    echo -e "${RED}Error: Qt not found. Run ./install_deps.sh first.${NC}"
    exit 1
fi

CFLAGS=$(pkg-config --cflags $QT_PKG)
LIBS=$(pkg-config --libs $QT_PKG)

# ARM optimization for Raspberry Pi
if [ "$ARCH" = "aarch64" ]; then
    OPT="-O2 -march=armv8-a"
elif [ "$ARCH" = "armv7l" ]; then
    OPT="-O2 -march=armv7-a -mfpu=neon"
else
    OPT="-O2"
fi

echo -e "${YELLOW}Compiling $SRC -> $OUT ($ARCH)...${NC}"

g++ -std=c++17 $OPT -Wall \
    $CFLAGS \
    "$SRC" \
    $LIBS -lm \
    -o "$OUT"

SIZE=$(du -sh "$OUT" | cut -f1)
echo -e "${GREEN}✓ Build successful: ./$OUT ($SIZE)${NC}"

# Platform binary for GitHub Releases
PLATFORM_OUT="qttop_linux_${ARCH}"
cp "$OUT" "$PLATFORM_OUT"
echo -e "${GREEN}✓ Platform binary: ./$PLATFORM_OUT${NC}"
echo ""
echo -e "${YELLOW}Run: ./$OUT${NC}"
