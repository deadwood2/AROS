#!/bin/bash

check_location ()
{
    if [[ ! -d $(pwd)/AROS/scripts ]]; then
        printf "This script must be placed next to AROS source repository (same top level directory)\n"
        printf "Exiting...\n"
        exit 1
    fi
}

PORTS_DIR=$(pwd)/portssources
CONFIGURE_OPTS=""

TOOLCHAIN_DIR=$(pwd)/toolchain-core-x86_64
BUILD_DIR=$(pwd)/toolchain-core-x86_64-build
TOOLCHAIN_BUILD=yes
CONFIGURE_TARGET=linux-x86_64
MAKE_TARGET="-s crosstools"

APT_PACKAGES="git gcc g++ make gawk bison flex bzip2 netpbm autoconf automake libx11-dev libxext-dev libc6-dev liblzo2-dev libxxf86vm-dev libpng-dev libsdl1.2-dev byacc python3-mako libxcursor-dev cmake yasm curl nasm unzip"

install_missing_packages ()
{
    # Only do package management when apt is available
    if ! command -v apt >/dev/null 2>&1 && ! command -v apt-get >/dev/null 2>&1; then
        printf "apt not found. Skipping dependency check\n"
        return
    fi

    # Need root privileges to install packages
    SUDO=""
    if [ "$(id -u)" != 0 ]; then
        if ! command -v sudo >/dev/null 2>&1; then
            printf "Not running as root and sudo not found. Cannot install packages\n"
            exit 1
        fi
        SUDO="sudo"
    fi

    # Check which packages are missing
    MISSING_PACKAGES=""
    for pkg in $APT_PACKAGES; do
        if ! dpkg -s $pkg >/dev/null 2>&1; then
            MISSING_PACKAGES="$MISSING_PACKAGES $pkg"
        fi
    done

    if [ -z "$MISSING_PACKAGES" ]; then
        printf "All required packages are installed\n"
        return
    fi

    printf "Missing packages:%s\n" "$MISSING_PACKAGES"
    printf "Installing...\n"

    $SUDO apt-get update
    $SUDO apt-get install -y $MISSING_PACKAGES
    local INSTALL_STATUS=$?
    if [ "$INSTALL_STATUS" != 0 ]; then
        printf "Package installation failed. Exiting\n"
        exit 1
    fi
}

build_crosscompiler ()
{
    # MAKE_JOBS controls the number of parallel make jobs
    if  [ x$MAKE_JOBS = x ]; then
        MAKE_JOBS=3
    fi

    if [ -z "$TOOLCHAIN_DIR" ]; then
        printf "Toolchain directory not set. Exiting\n"
        exit 0
    fi

    # Skip building if toolchain is already installed
    if [ -f "$TOOLCHAIN_DIR/.installed" ]; then
        printf "Toolchain already installed in %s. Skipping build\n" $TOOLCHAIN_DIR
        return
    fi

    # Listing directories
    printf "Toolchain : "
    printf $TOOLCHAIN_DIR
    printf "\nBuild : "
    printf $BUILD_DIR
    printf "\nPorts sources : "
    printf $PORTS_DIR
    printf "\n"
    sleep 3

    rm -rf $BUILD_DIR
    mkdir $BUILD_DIR

    # Delete toolchain directory only if toolchain is being build
    if [ "$TOOLCHAIN_BUILD" = yes ]; then
        rm -rf $TOOLCHAIN_DIR
        mkdir $TOOLCHAIN_DIR
    fi

    # Main build
    cd $BUILD_DIR
    ../AROS/configure --target=$CONFIGURE_TARGET --with-aros-toolchain-install=$TOOLCHAIN_DIR --with-portssources=$PORTS_DIR $CONFIGURE_OPTS $EXTRA_CONFIGURE_OPTS
    make $MAKE_TARGET -j $MAKE_JOBS
    local MAKE_STATUS=$?
    if [[ $MAKE_STATUS = 0 ]] && [[ -n $MAKE_TARGET_2 ]]; then
        make $MAKE_TARGET_2 -j $MAKE_JOBS
        MAKE_STATUS=$?
    fi
    if [[ $MAKE_STATUS = 0 ]] && [[ -n $MAKE_TARGET_3 ]]; then
        make $MAKE_TARGET_3 -j $MAKE_JOBS
        MAKE_STATUS=$?
    fi
    cd ..

    # Mark toolchain as installed if toolchain was freshly built and there were no errors
    if [[ $MAKE_STATUS = 0 ]] && [[ "$TOOLCHAIN_BUILD" = yes ]]; then
        touch $TOOLCHAIN_DIR/.installed
    fi

    # Delete build directory if toolchain is being build and there were no errors
    if [[ $MAKE_STATUS = 0 ]] && [[ "$TOOLCHAIN_BUILD" = yes ]]; then
        rm -rf $BUILD_DIR
    fi
}

SDK_URL="https://axrt.org/download/eleven/x86_64-v1/ElevenSDK-1.0.x86-64-aros.zip"
SDK_ZIP=$(pwd)/ElevenSDK-1.0.x86-64-aros.zip
CROSS_DIR=$(pwd)/cross-x86_64-aros

install_eleven_sdk ()
{
    # Only run when the cross compiler was built successfully
    if [ ! -f "$TOOLCHAIN_DIR/.installed" ]; then
        printf "Cross compiler not installed. Skipping ElevenSDK install\n"
        return
    fi

    mkdir -p $CROSS_DIR

    # Skip when SDK is already unpacked
    if [ -d "$CROSS_DIR/Development/include" ] && [ -d "$CROSS_DIR/Development/lib" ]; then
        printf "ElevenSDK already installed in %s. Skipping\n" $CROSS_DIR
        return
    fi

    # Download the SDK (reuse previously downloaded zip when present)
    if [ ! -f "$SDK_ZIP" ]; then
        printf "Downloading ElevenSDK...\n"
        curl -fSL -o $SDK_ZIP $SDK_URL
        local CURL_STATUS=$?
        if [ "$CURL_STATUS" != 0 ]; then
            printf "ElevenSDK download failed. Exiting\n"
            exit 1
        fi
    fi

    # Unpack Development/include and Development/lib into the cross directory
    unzip -o -q $SDK_ZIP "Development/include/*" "Development/lib/*" -d $CROSS_DIR
    local UNZIP_STATUS=$?
    if [ "$UNZIP_STATUS" != 0 ]; then
        printf "ElevenSDK unpack failed. Exiting\n"
        exit 1
    fi

    # Verify the expected layout
    if [ ! -d "$CROSS_DIR/Development/include" ] || [ ! -d "$CROSS_DIR/Development/lib" ]; then
        printf "ElevenSDK contents not found in archive. Exiting\n"
        exit 1
    fi

    printf "ElevenSDK installed in %s\n" $CROSS_DIR
}

install_crosss_cripts ()
{
    # Only run when the cross compiler was built successfully
    if [ ! -f "$TOOLCHAIN_DIR/.installed" ]; then
        printf "Cross compiler not installed. Skipping cross scripts\n"
        return
    fi

    mkdir -p $CROSS_DIR

    # gcc/g++ get a sysroot pointing at the unpacked SDK, other tools are passed through
    for tool in ar as g++ gcc ranlib strip; do
        wrapper=$CROSS_DIR/x86_64-aros-$tool
        if [ $tool = gcc ] || [ $tool = g++ ]; then
            printf '#!/bin/sh\nexec %s/%s --sysroot=%s/Development "$@"\n' $TOOLCHAIN_DIR x86_64-aros-$tool $CROSS_DIR > $wrapper
        else
            printf '#!/bin/sh\nexec %s/%s "$@"\n' $TOOLCHAIN_DIR x86_64-aros-$tool > $wrapper
        fi
        chmod +x $wrapper
    done

    printf "Cross scripts installed in %s\n" $CROSS_DIR
}

check_location

# STEP 1 - check and install required packages
install_missing_packages

# STEP 2 - build crosscompiler
build_crosscompiler

# STEP 3 - install ElevenSDK
install_eleven_sdk

# STEP 4 - install cross scripts
install_crosss_cripts
