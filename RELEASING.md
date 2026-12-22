# Releasing a new version

1. Set the new version in two places: `project(tonewright VERSION x.y.z ...)` in `CMakeLists.txt`
   and `pkgver=` in `packaging/arch/PKGBUILD`.
2. Check it: `cmake --build build && QT_QPA_PLATFORM=offscreen ./build/tonewright --selftest`.
3. Commit, then tag and push: `git tag vx.y.z && git push && git push --tags`.
   The GitHub workflow builds the Arch, Debian and Fedora packages and attaches them to a release.
4. AUR: in your clone of the AUR repository, copy `packaging/aur/PKGBUILD`, set `pkgver`, then
   `updpkgsums && makepkg --printsrcinfo > .SRCINFO`, test with `makepkg -si`, commit and push.
   Arch users then get the update through their AUR helper (`yay -Syu`).

First-time AUR setup: create an account on aur.archlinux.org, add your SSH public key, then
`git clone ssh://aur@aur.archlinux.org/tonewright.git` (an empty repository is created on first push).
