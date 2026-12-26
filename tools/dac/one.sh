#!/bin/bash
# one.sh <seed>: one input through both (check.sh)
python3 -I script.py $1 $O/$1.in
$O/ours $O/$1.in $O/$1.a > $O/$1.at 2> $O/$1.err || echo "$1 stopped"
$O/ref $O/$1.in $O/$1.b > $O/$1.bt || echo "$1 reference stopped"
if cmp -s $O/$1.a $O/$1.b && cmp -s $O/$1.at $O/$1.bt; then echo same; rm -f $O/$1.*; else echo "$1 differs"; fi
rm -f $O/$1.a $O/$1.b
