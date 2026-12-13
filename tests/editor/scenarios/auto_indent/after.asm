main
    push {r4, lr}
    bl helper
    x
    pop {r4, pc}
    INCLUDE util.inc.tns
count
    DCD 0
