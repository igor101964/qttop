#!/bin/bash
# install_deps.sh — setup dependencies for QttTop
# Art2Dec SoftLab, 2026
# Supporting: Ubuntu 22.04/24.04 x86_64, Raspberry Pi OS (Bookworm/Bullseye)
# MIT License

set -e

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m'

echo -e "${BLUE}"
echo "╔════════════════════════════════════════╗"
echo "║   QttTop — dependency installer        ║"
echo "║   Art2Dec SoftLab, 2026                ║"
echo "╚════════════════════════════════════════╝"
echo -e "${NC}"

# Detect platform
ARCH=$(uname -m)
OS=$(. /etc/os-release && echo "$ID")
VER=$(. /etc/os-release && echo "$VERSION_ID")

echo -e "${YELLOW}Platform: $OS $VER ($ARCH)${NC}"

# Check Debian/Ubuntu-based
if ! command -v apt-get &>/dev/null; then
    echo -e "${RED}Error: apt-get not found. Only Debian/Ubuntu-based systems supported.${NC}"
    exit 1
fi

echo -e "${YELLOW}Updating package lists...${NC}"
sudo apt-get update -qq

# Base build tools
echo -e "${YELLOW}Installing build tools...${NC}"
sudo apt-get install -y \
    build-essential \
    g++ \
    pkg-config \
    pciutils \
    2>/dev/null

# Qt6 — check availability depending on OS version
echo -e "${YELLOW}Installing Qt6...${NC}"

if apt-cache show qt6-base-dev &>/dev/null; then
    # Ubuntu 22.04+, Raspberry Pi OS Bookworm
    sudo apt-get install -y \
        qt6-base-dev \
        libqt6widgets6 \
        libqt6core6 \
        libqt6gui6 \
        2>/dev/null
    echo -e "${GREEN}Qt6 installed from apt.${NC}"
elif apt-cache show qt6-base-dev-tools &>/dev/null; then
    sudo apt-get install -y \
        qt6-base-dev-tools \
        2>/dev/null
    echo -e "${GREEN}Qt6 tools installed.${NC}"
else
    echo -e "${RED}Qt6 not found in apt. Trying alternative...${NC}"
    if apt-cache show qt5-default &>/dev/null; then
        sudo apt-get install -y qt5-default qtbase5-dev 2>/dev/null
        echo -e "${YELLOW}Warning: Qt5 installed as fallback. QttTop requires Qt6.${NC}"
    else
        sudo apt-get install -y qtbase5-dev qt5-qmake 2>/dev/null
        echo -e "${YELLOW}Warning: Qt5 installed. Consider upgrading OS for Qt6 support.${NC}"
    fi
fi

# OpenGL support (required by Qt on some systems)
echo -e "${YELLOW}Installing OpenGL support...${NC}"
sudo apt-get install -y \
    libgl1-mesa-dev \
    libglu1-mesa-dev \
    2>/dev/null || true

# Additional packages for Raspberry Pi
if [ "$ARCH" = "aarch64" ] || [ "$ARCH" = "armv7l" ]; then
    echo -e "${YELLOW}Raspberry Pi detected — installing additional packages...${NC}"
    sudo apt-get install -y \
        libxcb-cursor0 \
        libxcb-icccm4 \
        libxcb-keysyms1 \
        libxcb-shape0 \
        libxcb-xinerama0 \
        libxkbcommon-x11-0 \
        2>/dev/null || true

    echo ""
    echo -e "${YELLOW}Raspberry Pi notes:${NC}"
    echo -e "  To suppress Qt platform warnings, add to ~/.bashrc:"
    echo -e "  ${GREEN}export QT_QPA_PLATFORM=xcb${NC}"
    echo ""
    echo -e "  To fix runtime directory permissions:"
    echo -e "  ${GREEN}chmod 700 /run/user/\$(id -u)${NC}"
    echo -e "  (add to ~/.bashrc to persist across reboots)"
fi

echo ""
echo -e "${GREEN}✓ Dependencies installed successfully!${NC}"
echo ""

# Show Qt version
if command -v qmake6 &>/dev/null; then
    echo -e "${BLUE}Qt version: $(qmake6 --version | head -1)${NC}"
elif command -v qmake &>/dev/null; then
    echo -e "${BLUE}Qt version: $(qmake --version | head -1)${NC}"
fi

echo ""
echo -e "${YELLOW}To build QttTop:${NC}"
echo "  g++ -std=c++17 -O2 -Wall \\"
echo "      \$(pkg-config --cflags Qt6Widgets Qt6Core Qt6Gui) \\"
echo "      qttop.cpp \\"
echo "      \$(pkg-config --libs Qt6Widgets Qt6Core Qt6Gui) -lm \\"
echo "      -o qttop"
echo ""
echo -e "${YELLOW}Or simply run:${NC}"
echo "  ./build.sh"
echo ""
