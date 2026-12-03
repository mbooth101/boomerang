#!/bin/sh
# Build requirements, keep in step with data/boomerang.spec.in
set -eu
dnf -y install \
  meson gcc gettext intltool desktop-file-utils \
  'pkgconfig(appstream-glib)' \
  'pkgconfig(epoxy)' \
  'pkgconfig(glib-2.0)' \
  'pkgconfig(gtk4)'
