    .section .rodata
    .global profile_start, profile_end
profile_start:
    .incbin "sdk/examples/probe.json"
profile_end:
