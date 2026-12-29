# simpleidevice

Rust FFI bindings to the simpleidevice high-level C API.

This crate links against the `simpleidevice-1.0` shared library and
generates bindings from the bundled C headers at build time.

## Usage

```rust
use simpleidevice::sid_device_list_new;

fn main() {
    // All `sid_*` functions from include/simpleidevice/*.h are available.
}
```

## Coverage

Every public `sid_*` function is generated from the umbrella header
`simpleidevice/simpleidevice.h`. The crate does not yet provide
high-level wrappers; call the generated functions directly.