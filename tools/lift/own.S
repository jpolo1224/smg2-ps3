# The game's lengths and square roots as a PS3 does them best. The Wii takes a quick guess at 1 / root and betters it; the
# PS3's guess is a worse one, and a root and a division instead cost 160 steps. tools/lift/own.sh makes own.inc of this.
# r3, r4: places of three floats; f1 gives back. r13 + 29752 holds 1.0 (lift.h: ctx::ONE).
	.machine "cell"
length:			# 805C8B60: the length of (r3)
	clrldi	3, 3, 32
	lfs	0, 0(3)
	lfs	1, 8(3)
	lfs	2, 4(3)
	fmuls	0, 0, 0
	fmuls	2, 2, 2
	fmadds	1, 1, 1, 0
	fadds	1, 1, 2
	fsqrts	1, 1
	blr
distance:		# 805C8C10: from (r3) to (r4)
	clrldi	3, 3, 32
	clrldi	4, 4, 32
	lfs	0, 0(3)
	lfs	1, 4(3)
	lfs	2, 8(3)
	lfs	3, 0(4)
	lfs	4, 4(4)
	lfs	5, 8(4)
	fsubs	0, 0, 3
	fsubs	1, 1, 4
	fsubs	2, 2, 5
	fmuls	1, 1, 1
	fmuls	2, 2, 2
	fmadds	0, 0, 0, 1
	fadds	1, 0, 2
	fsqrts	1, 1
	blr
root:			# 80007B60: of f1, and f1 itself when it is not above 0
	fsubs	0, 1, 1
	fcmpu	0, 1, 0
	blelr
	fsqrts	1, 1
	blr
turned_root:		# 8000D7A0: 1 / root of f1, and f1 itself when it is not above 0
	fsubs	0, 1, 1
	fcmpu	0, 1, 0
	blelr
	fsqrts	1, 1
	lfs	0, 29752(13)
	fdivs	1, 0, 1
	blr
direction:		# 805C8AC0: (r3) made as long as 1, to (r4)
	clrldi	3, 3, 32
	clrldi	4, 4, 32
	li	5, 16
	li	6, 4
	lvlx	0, 0, 3
	lvrx	1, 5, 3
	vspltisw 2, -1
	vor	0, 0, 1
	vslw	2, 2, 2		# -0
	vspltisw 3, 1
	vmaddfp	4, 0, 0, 2	# squares
	vcfsx	10, 3, 0	# 1
	vcfsx	11, 3, 1	# 1/2
	li	7, 8
	vsldoi	5, 4, 4, 4
	vsldoi	6, 4, 4, 8
	lvsr	12, 0, 4
	vaddfp	5, 5, 4
	vaddfp	5, 5, 6		# their sum
	vrsqrtefp 7, 5
	vmaddfp	8, 7, 5, 2	# n g
	vmaddfp	9, 7, 11, 2	# g / 2
	vnmsubfp 8, 8, 7, 10	# 1 - n g g
	vmaddfp	7, 8, 9, 7
	vspltw	7, 7, 0
	vmaddfp	0, 0, 7, 2
	vperm	0, 0, 0, 12
	stvewx	0, 0, 4
	stvewx	0, 6, 4
	stvewx	0, 7, 4
	blr
end:
