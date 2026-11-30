@ Minimal 3DS userland program used to build the rom_* seeds (see gen_seeds.py).
@ Exercises a few SVCs and the srv: / APT:U IPC path, then sleeps in a loop.
	.syntax unified
	.arm
	.section .text
	.global _start
_start:
	svc 0x28                 @ GetSystemTick
	adr r0, msg
	mov r1, #(msgend - msg)
	svc 0x3D                 @ OutputDebugString
	sub sp, sp, #16
	mov r0, sp
	adr r1, srvname
	svc 0x2D                 @ ConnectToPort("srv:") -> r1 = handle
	mov r5, r1
	mrc p15, 0, r4, c13, c0, 3   @ TLS
	ldr r0, =0x00010002      @ srv::RegisterClient
	str r0, [r4, #0x80]
	mov r0, #0x20
	str r0, [r4, #0x84]
	mov r0, r5
	svc 0x32                 @ SendSyncRequest
	ldr r0, =0x00050100      @ srv::GetServiceHandle("APT:U")
	str r0, [r4, #0x80]
	ldr r0, aptname
	str r0, [r4, #0x84]
	ldr r0, aptname + 4
	str r0, [r4, #0x88]
	mov r0, #5
	str r0, [r4, #0x8C]
	mov r0, #0
	str r0, [r4, #0x90]
	mov r0, r5
	svc 0x32
	ldr r6, [r4, #0x8C]      @ APT handle
	ldr r0, =0x00010040      @ APT::GetLockHandle(0)
	str r0, [r4, #0x80]
	mov r0, #0
	str r0, [r4, #0x84]
	mov r0, r6
	svc 0x32
	ldr r7, absptr           @ absolute pointer (patched by the 3DSX relocation)
	ldr r7, [r7]
loop:
	ldr r0, =1000000
	mov r1, #0
	svc 0x0A                 @ SleepThread(1ms)
	b loop
	.ltorg
absptr:
	.word msg
msg:
	.ascii "panda seed"
msgend:
	.align 2
srvname:
	.asciz "srv:"
	.align 2
aptname:
	.ascii "APT:U\0\0\0"
