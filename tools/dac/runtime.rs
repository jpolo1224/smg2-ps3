// Stands in for the part of Faceship's runtime that its sound program needs.
static mut MEM: [u8; 4 << 20] = [0; 4 << 20];
#[derive(Clone, Copy)]
pub struct Mem;
fn all() -> &'static mut [u8] { unsafe { &mut *std::ptr::addr_of_mut!(MEM) } }
impl Mem {
    pub fn is_ram(a: u32, n: u32) -> bool { a >= 0x8000_0000 && (a - 0x8000_0000) as u64 + n as u64 <= 4 << 20 }
    pub fn bytes(&self, a: u32, n: u32) -> Option<&'static [u8]> { Self::is_ram(a, n).then(|| { let o = (a - 0x8000_0000) as usize; &all()[o..o + n as usize] }) }
    pub fn write_bytes(&self, a: u32, b: &[u8]) { let o = (a - 0x8000_0000) as usize; all()[o..o + b.len()].copy_from_slice(b); }
}
