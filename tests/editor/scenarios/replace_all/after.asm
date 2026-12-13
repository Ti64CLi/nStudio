main
    push {r5, lr}
    bl helper
    pop {r5, pc}
    INCLUDE util.inc.tns
count
    DCD 0
