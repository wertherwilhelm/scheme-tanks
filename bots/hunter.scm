; HUNTER / close the gap and keep shooting.
; All angles are degrees; positive turns are clockwise. The helpers used here
; (steer-toward!, aim-toward!, aimed-at?) come from scheme/prelude.scm.
(define (tick)
  (steer-toward! (enemy-bearing))
  (throttle! (if (> (enemy-distance) 200) 1 -0.35))
  (aim-toward! (enemy-bearing))
  (if (and (enemy-visible?) (aimed-at? (enemy-bearing) 9))
      (fire!)))
