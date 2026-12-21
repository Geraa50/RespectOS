    .section .rodata
    .global profile_start, profile_end
profile_start:
    .incbin "sdk/examples/probe.json"
profile_end:
    .global calc_start, calc_end
calc_start:
    .incbin "/home/geraa/.local/state/respectos/7047abd9-c790-4afd-8a26-337de244dd10/calc.hype", 52, 195
calc_end:
    .global snake_start, snake_end
snake_start:
    .incbin "/home/geraa/.local/state/respectos/d3b24e67-726a-420c-9d19-54f0d0d3d98a/snake.hype", 52, 191
snake_end:
