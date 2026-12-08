; PLAYER / you drive: arrow keys to move and turn, space to fire.
; Click the battlefield first, so the keys go to the tank and not to this editor.
;
; (key-down? 'up) is true while that key is held.
; The keys are: up, down, left, right, space.
;
; The turret is kept pointing where the hull points. For a gunner that aims
; for you while you drive, change the (aim-toward! ...) line to:
;     (aim-toward! (lead-bearing))
(define (tick)
  (throttle! (cond ((key-down? 'up) 1)
                   ((key-down? 'down) -1)
                   (else 0)))
  (turn! (cond ((key-down? 'left) -6)
               ((key-down? 'right) 6)
               (else 0)))
  (aim-toward! (heading))
  (if (key-down? 'space)
      (fire!)))
