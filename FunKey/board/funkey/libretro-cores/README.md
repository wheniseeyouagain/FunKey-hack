# Bundled Libretro Cores

Place your core shared libraries (`*_libretro.so`) in this directory.

During image build, `post-build.sh` will copy all `*.so` files from this folder to:

- `/usr/games`

inside the target root filesystem.

Runtime core lookup priority is:

1. `/mnt/Libretro/cores` (external cores, higher priority)
2. `/usr/games` (built-in fallback)

Recommended workflow:

1. Copy core files into this folder.
2. Build with `make FunKey/all` (or your usual FunKey build target).
3. Flash the generated image/update.

Notes:

- Keep original filenames when possible.
- If your launcher expects a different name, create a symlink in this folder.
- Avoid committing unknown binaries unless you trust their source/license.
