ARG FEDORA_VERSION=44
FROM registry.fedoraproject.org/fedora:${FEDORA_VERSION}

# Changes to these build requirements must be reflected in the RPM spec file
RUN dnf -y install \
      meson \
      gcc \
      gettext \
      intltool \
      desktop-file-utils \
      'pkgconfig(appstream-glib)' \
      'pkgconfig(epoxy)' \
      'pkgconfig(glib-2.0)' \
      'pkgconfig(gtk4)' \
    && dnf clean all
