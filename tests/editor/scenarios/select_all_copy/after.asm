main
    push {r4, lr}
    bl helper
    pop {r4, pc}
    INCLUDE util.inc.tns
count
    DCD 0
main
    push {r4, lr}
    bl helper
    pop {r4, pc}
    INCLUDE util.inc.tns
count
    DCD 0
