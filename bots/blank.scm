; BLANK / a starting point: (tick) is called 30 times a second.
; Set this tick's commands and return. Globals keep their values between ticks.
(define (tick)
  (steer-toward! (enemy-bearing))       ; turn the hull toward the nearest enemy
  (throttle! 0.5)                       ; -1 (reverse) to 1 (full ahead)
  (aim-toward! (enemy-bearing))         ; turn the turret
  (if (enemy-visible?)                  ; no block in the way?
      (fire!)))
