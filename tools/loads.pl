#!/usr/bin/perl
# loads.pl <in.s >out.s: every load and store of our code notes its address in a ring (TRACE_LOADS=1 bash tools/build.sh),
# unless its line of 128 bytes was touched just before (a table of 256 lines stands for the first cache). The runtime writes
# the ring to debug/loads.bin, tools/loads.py asks a model of the PS3's caches what had to come from memory.
# An entry is the address, then the instruction (lowest bit: a store; the next: only asked for ahead; highest byte: the thread). No condition register is touched.
use strict; my ($text, $was, $app, $n) = (0, 0, 0, 0); my @out;
while (my $l = <STDIN>) {
    if ($l =~ /^#APP/) { $app = 1 } elsif ($l =~ /^#NO_APP/) { $app = 0 }
    if ($l =~ /^\s*\.text/) { ($was, $text) = ($text, 1) }
    elsif ($l =~ /^\s*\.previous/) { ($was, $text) = ($text, $was) }
    elsif ($l =~ /^\s*\.section\s+"?([^",\s]+)/) { ($was, $text) = ($text, $1 =~ /^\.text/ ? 1 : 0) }
    elsif ($l =~ /^\s*\.(data|bss|toc)\b/) { ($was, $text) = ($text, 0) }
    if ($text && !$app) {
        my $ea;
        if ($l =~ /^\t(?:l(?:bz|hz|ha|wz|wa|d|fs|fd)u?|st(?:b|h|w|d|fs|fd)u?)\s+\d+,([^()\s]*)\((\d+)\)\s*$/) { $ea = "addi 11,$2,$1" if $2 != 1 && $2 != 2 && $2 != 0 && $1 !~ /\@toc$/ }
        elsif ($l =~ /^\t(?:l(?:bz|hz|ha|wz|wa|d|fs|fd|v|ve[bhw])u?x|lvxl|st(?:b|h|w|d|fs|fd|v|ve[bhw]|fiw)u?xl?|l[hw]brx|st[hw]brx|lv[lr]x|stv[lr]x)\s+\d+,(\d+),(\d+)\s*$/) { $ea = $1 == 0 ? "mr 11,$2" : "add 11,$1,$2" if $1 != 1 && $2 != 1 }
        elsif ($l =~ /^\tdcbt\s+(\d+),(\d+)/) { $ea = $1 == 0 ? "mr 11,$2" : "add 11,$1,$2" }
        if ($ea) {
            my $s = $l =~ /^\tst/ ? 1 : $l =~ /^\tdcbt/ ? 2 : 0;
            push @out, split /^/, join("\n\t", "\tstd 9,-320(1)", "std 10,-328(1)", "std 11,-336(1)", "std 12,-344(1)", $ea, "srwi 12,11,7", "rlwinm 10,12,2,22,29",
                'lis 9,ps3_load_lines@ha', 'addi 9,9,ps3_load_lines@l', "add 10,10,9", "lwz 9,0(10)", "stw 12,0(10)", "xor 12,12,9", "cntlzw 12,12", "srwi 12,12,5", "xori 12,12,1", "slwi 12,12,3",
                'lis 10,ps3_load_at@ha', 'lwz 9,ps3_load_at@l(10)', "add 12,12,9", "rlwinm 12,12,0,9,31", 'stw 12,ps3_load_at@l(10)',
                'lis 10,ps3_loads@ha', 'addi 10,10,ps3_loads@l', "add 10,10,9", "stw 11,0(10)", "lis 12,.LT$n\@ha", "addi 12,12,.LT$n\@l+$s", "rlwimi 12,13,16,0,7", "stw 12,4(10)",
                "ld 12,-344(1)", "ld 11,-336(1)", "ld 10,-328(1)", "ld 9,-320(1)") . "\n.LT$n:\n"; $n++;
        }
    }
    push @out, $l;
}
# a conditional branch reaches 32 KB: past that it goes by way of a plain one (as in blocks.pl)
my ($at, %where, @here, $k) = (0); for my $l (@out) { $where{$1} = $at if $l =~ /^([.\w\$]+):/; push @here, $at; $at += 4 if $l =~ /^\t[a-z]/ }
for my $i (0 .. $#out) {
    if ($out[$i] =~ /^\t(b(?!\s|l\s)\S+)\s+((?:\S+,\s*)?)(\.L\w+)\s*$/ && defined $where{$3} && abs($where{$3} - $here[$i]) > 24000) { $k++; $out[$i] = "\t$1 $2.LY$k\n\tb .LZ$k\n.LY$k:\n\tb $3\n.LZ$k:\n" }
    print $out[$i];
}
