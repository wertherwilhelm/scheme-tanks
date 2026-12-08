; ROVER / wander the arena, weaving, and fire at whatever is in view.
(define clock 0)
(define (tick)
  (set! clock (+ clock 1))
  (if (< (scan (heading)) 70)
      (turn! 6)                                        ; something ahead: swing away
      (turn! (if (< (modulo clock 180) 90) 1.5 -1.5))) ; otherwise weave
  (throttle! 0.85)
  (aim-toward! (enemy-bearing))
  (if (enemy-visible?)
      (fire!)))
