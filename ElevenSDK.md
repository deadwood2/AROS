## Approaches

There are two ways you can get a cross-compiler setup for building applications that will run with Eleven:

* Current - build from source using the method described below

* Legacy: Since 64-bit Eleven applications are simply ABIv11 applications, following methods work as well:
    * If you have existing ABIv11 cross-compiler setup, it can be used
    * You can use docker image with x86_64 ABIv11 cross-compiler, see here: https://github.com/BlitterStudio/aros-compiler-docker
    * You can follow this tutorial to do a local build from sources: https://arosnews.github.io/how-to-cross-compile-aros-hosted-wsl/

Note: when using "Legacy" method, be sure to update your includes and libraries from latest SDK package available at: https://axrt.org/downloads-eleven


## Building from sources

### Required packages

Please install these packages before moving to next step. Below is a reference list for Debian-based distributions. Reference build system is Ubuntu 22.04/24.04 amd64.

    git gcc g++ make gawk bison flex bzip2 netpbm autoconf automake libx11-dev libxext-dev libc6-dev liblzo2-dev libxxf86vm-dev libpng-dev libsdl1.2-dev byacc python3-mako libxcursor-dev cmake yasm curl nasm

### Clone & build

    $ cd <myprojects>
    $ mkdir elevensdk
    $ cd elevensdk
    $ git clone https://github.com/deadwood2/AROS.git AROS
    $ cp ./AROS/scripts/elevensdk.rebuild.sh .
    $ ./elevensdk.rebuild.sh

The script will install dependencies (if on a linux distribution supporting apt), build cross-compiler, download current SDK headers/libraries and install them together with cross-compiler links

### Usage

Once the process is complete, ready to use cross-compiler links are available in `cross-x86_64-aros` subdirectory. Add that directory to path and simply use `x86_64-aros-gcc` etc.
