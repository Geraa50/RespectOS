    .section .rodata
    .global profile_start, profile_end
profile_start:
    .incbin "sdk/examples/probe.json"
profile_end:
    .global calc_start, calc_end
calc_start:
    .incbin "sdk/examples/calc.json"
calc_end:
    .global snake_start, snake_end
snake_start:
    .incbin "sdk/examples/snake.json"
snake_end:
