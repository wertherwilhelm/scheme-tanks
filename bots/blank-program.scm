; BLANK PROGRAM / a starting point written as (run): one procedure for the whole match.
; Call (next-tick!) each time this tick's commands are set. Loops and local variables
; replace the globals a (tick) program would need.
(define (run)
  (let loop ((ticks 0))
    (steer-toward! (enemy-bearing))
    (throttle! (if (< (modulo ticks 120) 90) 0.6 -0.6))    ; three seconds on, one back
    (aim-toward! (enemy-bearing))
    (if (enemy-visible?)
        (fire!))
    (next-tick!)
    (loop (+ ticks 1))))
