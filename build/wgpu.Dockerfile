# Builds wgpu-native from source with small GPU memory blocks (8 MiB rather than 128 MiB).
FROM rust:1-trixie AS build
ARG WGPU_NATIVE_TAG
ARG WGPU_NATIVE_COMMIT
RUN apt-get update && apt-get install -y --no-install-recommends clang libclang-dev && rm -rf /var/lib/apt/lists/*
RUN git clone --depth 1 --recurse-submodules --shallow-submodules -b "$WGPU_NATIVE_TAG" \
        https://github.com/gfx-rs/wgpu-native.git /src \
    && test "$(git -C /src rev-parse HEAD)" = "$WGPU_NATIVE_COMMIT"
WORKDIR /src
RUN grep -q 'memory_hints: Default::default(),' src/conv.rs \
    && sed -i 's/memory_hints: Default::default(),/memory_hints: wgt::MemoryHints::MemoryUsage,/' src/conv.rs
RUN CARGO_PROFILE_RELEASE_DEBUG=0 cargo build --release --locked
RUN mkdir -p /out/lib /out/include/webgpu /out/doc \
    && cp target/release/libwgpu_native.so /out/lib/ && strip --strip-unneeded /out/lib/libwgpu_native.so \
    && cp ffi/wgpu.h ffi/webgpu-headers/webgpu.h /out/include/webgpu/ && cp LICENSE* /out/doc/

FROM scratch
COPY --from=build /out /
