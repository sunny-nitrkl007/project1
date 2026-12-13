BUILD_DIR ?= build
PREFIX ?= /usr/local
CMAKE_ARGS ?=

.PHONY: all configure test install clean
all: configure
	cmake --build "$(BUILD_DIR)"

configure:
	cmake -S . -B "$(BUILD_DIR)" -DCMAKE_INSTALL_PREFIX="$(PREFIX)" $(CMAKE_ARGS)

test: all
	cd "$(BUILD_DIR)" && ctest --output-on-failure

install: all
	cmake --install "$(BUILD_DIR)"

clean:
	cmake --build "$(BUILD_DIR)" --target clean
