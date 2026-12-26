extern crate sb4_runtime;
use sb4_runtime::Mem;
#[path = "DAC/mod.rs"]
mod dac;
fn main() {
    let a: Vec<String> = std::env::args().collect(); let s = std::fs::read(&a[1]).unwrap(); let mut p = 0; let mut n = 0u32;
    let w = |p: &mut usize| { let x = u32::from_be_bytes(s[*p..*p + 4].try_into().unwrap()); *p += 4; x };
    let mut d = dac::Dac::default(); let mut o = Vec::new(); d.start(&mut o); let mut text = String::new();
    loop {
        for (m, r) in o.drain(..) { text += &format!("{m:08x} {}\n", r as u8); }
        if n > 0 && n % 5 == 0 && (p == s.len() || s[p] != b'M' || true) { }
        if p == s.len() { break; }
        let c = s[p]; p += 1;
        if c == b'M' { let a = w(&mut p); let l = w(&mut p) as usize; Mem.write_bytes(a, &s[p..p + l]); p += l; continue; }
        d.handle_mail(w(&mut p), Mem, &mut o); n += 1;
        for (m, r) in o.drain(..) { text += &format!("{m:08x} {}\n", r as u8); }
        if n % 5 == 0 { let mut h = 0u64; for x in Mem.bytes(0x8000_0000, 4 << 20).unwrap().chunks_exact(8) { h = (h ^ u64::from_le_bytes(x.try_into().unwrap())).wrapping_mul(0x9E3779B97F4A7C15); h ^= h >> 29; } text += &format!("mail {n} {h:016x}\n"); }
    }
    print!("{text}"); std::fs::write(&a[2], Mem.bytes(0x8000_0000, 4 << 20).unwrap()).unwrap();
}
