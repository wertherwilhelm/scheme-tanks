; ORBIT / circle the nearest enemy with the turret locked on.
; Globals persist between ticks and are private to this tank.
(define ticks 0)
(define (tick)
  (set! ticks (+ ticks 1))
  (steer-toward! (+ (enemy-bearing) 75))
  (throttle! (if (< (wall-distance) 55) -1 0.8))
  (aim-toward! (enemy-bearing))
  (if (enemy-visible?)
      (fire!)))
