INSTALLING COSMOE PACKAGES
==========================
Cosmoe provides prebuilt packages for Ubuntu and Fedora.  The packages are
kept in package repositories on GitHub Pages.  This file explains how to add
the repository, install Cosmoe, and keep Cosmoe up to date.

For all other systems, build Cosmoe from source.  See [COMPILING.md](COMPILING.md).

The packages are split into these parts:
 - `cosmoe`: the shared libraries, runtime add-ons, and data files (needed by all)
 - `cosmoe-apps`: the sample apps and command-line tools
 - `cosmoe-desktop`: the Cosmoe desktop environment (Tracker, Deskbar, and preference apps)
 - `cosmoe-dev`: the headers and tools for building apps using Cosmoe

Ubuntu packages are available for Ubuntu 24.04 and 26.04 on amd64.
Fedora packages are available for Fedora 44 on amd64.


UBUNTU
------

### Add the repository
Cosmoe signs its packages, so add the Cosmoe signing key first:

```bash
sudo install -d -m 0755 /etc/apt/keyrings
sudo curl -fsSL https://haydentech.github.io/cosmoe/apt/cosmoe.gpg \
    -o /etc/apt/keyrings/cosmoe.gpg
```

Each Ubuntu release has its own repository.  Use the codename of your system
to select it:

```bash
. /etc/os-release
echo "deb [signed-by=/etc/apt/keyrings/cosmoe.gpg] https://haydentech.github.io/cosmoe/apt/${VERSION_CODENAME} ${VERSION_CODENAME} main" \
    | sudo tee /etc/apt/sources.list.d/cosmoe.list
```

Then update the package list:

```bash
sudo apt update
```

### Install
Install the runtime and the sample apps:

```bash
sudo apt install cosmoe cosmoe-apps
```

If you want the full Cosmoe desktop experience and/or want to build apps using Cosmoe:

```bash
sudo apt install cosmoe-desktop
sudo apt install cosmoe-dev
```

### Update
Cosmoe will now be updated using the typical apt update/upgrade process.
```bash
sudo apt update
sudo apt upgrade
```

### Removal
To remove Cosmoe:

```bash
sudo apt remove cosmoe cosmoe-apps cosmoe-desktop cosmoe-dev
```

Use `sudo apt purge` instead of `sudo apt remove` to also remove configuration
files.  To remove the Cosmoe repository itself:

```bash
sudo rm /etc/apt/sources.list.d/cosmoe.list
sudo rm /etc/apt/keyrings/cosmoe.gpg
sudo apt update
```


FEDORA
------

### Add the repository
The Cosmoe repository file contains the package location and the signing key.
Download it into the repository directory:

```bash
sudo curl -fsSL https://haydentech.github.io/cosmoe/rpm/cosmoe.repo \
    -o /etc/yum.repos.d/cosmoe.repo
```

On Fedora releases that have the `config-manager` plugin, you can do the same
step with:

```bash
sudo dnf config-manager addrepo --from-repofile=https://haydentech.github.io/cosmoe/rpm/cosmoe.repo
```

### Install
Install the runtime and the sample apps:

```bash
sudo dnf install cosmoe cosmoe-apps
```

If you want the full Cosmoe desktop experience and/or want to build apps using Cosmoe:

```bash
sudo dnf install cosmoe-desktop
sudo dnf install cosmoe-dev
```

### Update
```bash
sudo dnf upgrade
```

### Removal
To remove Cosmoe:

```bash
sudo dnf remove cosmoe cosmoe-apps cosmoe-desktop cosmoe-dev
```

To remove the repository itself:

```bash
sudo rm /etc/yum.repos.d/cosmoe.repo
```


TROUBLESHOOTING
---------------
 - If Ubuntu reports that the repository has no Release file, check that the
   codename in `/etc/apt/sources.list.d/cosmoe.list` matches your Ubuntu
   release.  Only Ubuntu 24.04 and 26.04 on amd64 have packages.
 - If Fedora reports that the repository metadata is not signed, confirm that
   `/etc/yum.repos.d/cosmoe.repo` is unchanged and that the system date and
   time are correct.
 - If a package is not found, the repository may not have builds for your
   distribution release.  In that case, build Cosmoe from source.
   See [COMPILING.md](COMPILING.md).
