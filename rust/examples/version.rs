fn main() {
    unsafe {
        let v = simpleidevice::sid_version();
        if v.is_null() {
            println!("null");
        } else {
            println!("{}", std::ffi::CStr::from_ptr(v).to_string_lossy());
        }
    }
}
