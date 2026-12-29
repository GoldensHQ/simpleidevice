#![allow(non_upper_case_globals, non_camel_case_types, non_snake_case, dead_code)]

include!(concat!(env!("OUT_DIR"), "/bindings.rs"));

/// Convenience re-export of the generated error type alias, when present.
pub use self::sid_error_t as SidError;
