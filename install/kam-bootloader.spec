# Built from the archive of tools/mkpkg.py:
#   rpmbuild -bb --define "kam_version 0.5" --define "_sourcedir DIR" FILE
Name:           kam-bootloader
Version:        %{kam_version}
Release:        1
Summary:        Small boot loader for UEFI and BIOS
License:        MIT AND BSD-2-Clause
URL:            https://github.com/KilimcininKorOglu/kam_bootloader
Source0:        %{name}-%{version}.tar.gz
BuildArch:      noarch
Requires:       util-linux, coreutils, gawk
Recommends:     efibootmgr, mokutil, sbsigntools, openssl

# The programs run before any system does: nothing here may change them.
%global __os_install_post %{nil}

%description
KAM starts Linux kernels, EFI programs and ISO files from a menu. After the
installation of this package run "kam-install install" to make it the boot
loader of this computer, and "kam-install uninstall" to go back.

%prep

%build

# kernel-install writes the boot entries here, so the hooks stay out.
%install
mkdir -p %{buildroot}%{_sbindir}
tar -C %{buildroot} -xzf %{SOURCE0} usr/lib/kam usr/share
ln -s ../lib/kam/kam-install %{buildroot}%{_sbindir}/kam-install

%post
if [ "$1" -gt 1 ]; then
    kam-install update ||
        echo "W: KAM on the disk is still the version from before" >&2
fi

%preun
if [ "$1" = 0 ] && [ -f /var/lib/kam/state ]; then
    kam-install uninstall
fi

%files
/usr/lib/kam
%{_sbindir}/kam-install
%license /usr/share/doc/%{name}/copyright
%license /usr/share/doc/%{name}/THIRD_PARTY_LICENSES.txt
