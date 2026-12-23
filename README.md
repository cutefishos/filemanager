# File Manager

Cutefish File Manager, simple to use, beautiful, and retain the classic PC interactive design.

<img src="screenshots/filemanager.png" alt="File Manager" width="945">

## Details pane

Click the right-pane button in the toolbar, choose **View → Details Pane**, or
press **Alt+P** to show or hide the right-hand pane. Select a file to see its
a large thumbnail or text excerpt, the name and type, and compact details below
(size, image resolution when available, dates and location). The fields switch to
a stacked layout when the pane is narrow or the system font is large. With
nothing selected, the pane shows the current folder, its visible item count
(or search result count), dates and full location. Drag the left edge of the pane to resize it, or
double-click the edge to reset its width. Visibility and width are remembered
across browser windows. For a real headless rendering of the pane after building
with `-DBUILD_TESTING=ON`:

```shell
build/tests/filemanager-capture details.png /absolute/path/to/folder 1100 650 1.5 list details select=picture.png
```

Remove `select=picture.png` for the current folder, and add `dark` to capture the
dark theme. This uses the real application layout and does not save preferences.

## Dependencies

File Manager is built on [cutefish-toolkit](https://github.com/cutefishos/cutefish-toolkit) and
the files library of [cutefish-framework](https://github.com/cutefishos/cutefish-framework);
install them first. The mount service needs FUSE, libssh, libsmbclient, libmtp and
libudev, and zlib, bzip2, liblzma and LZFSE for disk images; archives need libarchive
and libzip. Image drops use libcurl. GoogleTest for the tests.

Debian/Ubuntu:

```shell
sudo apt install build-essential cmake pkg-config libicu-dev libarchive-dev libzip-dev \
    libfuse3-dev libssh-dev libsmbclient-dev libmtp-dev libudev-dev zlib1g-dev libbz2-dev \
    liblzma-dev liblzfse-dev libgtest-dev libcurl4-openssl-dev
```

## Build

```shell
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

## Tests

```shell
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

## License

BSD-3-Clause; see [LICENSE](LICENSE).
