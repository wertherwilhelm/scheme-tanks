; AMBUSHER / hide behind a block, wait, then pop out and shoot.
;
; This brain is a PROGRAM, not a callback: it defines (run), which lasts the whole match,
; and calls (next-tick!) each time it has decided what to do this tick. Its three phases
; are three ordinary loops, one after another — no state machine, no globals.

(define (shoot-if-lined-up bearing tolerance)
  (if (and (enemy-visible?) (aimed-at? bearing tolerance))
      (fire!)))

(define (run)
  (let again ()

    ; 1. Break line of sight: drive around the enemy until a block is between us.
    (say! "hiding")
    (let hide ((ticks 0))
      (if (and (enemy-visible?) (< ticks 150))
          (begin
            (steer-toward! (+ (enemy-bearing) 110))
            (throttle! 1)
            (aim-toward! (enemy-bearing))
            (shoot-if-lined-up (enemy-bearing) 8)
            (next-tick!)
            (hide (+ ticks 1)))))

    ; 2. Sit still in cover with the gun trained on where they will appear.
    (say! "waiting")
    (let wait ((ticks 0))
      (if (and (not (enemy-visible?)) (< ticks 150))
          (begin
            (aim-toward! (enemy-bearing))
            (next-tick!)
            (wait (+ ticks 1)))))

    ; 3. Three seconds of aimed fire, edging forward.
    (say! "now!")
    (let burst ((ticks 0))
      (if (< ticks 90)
          (begin
            (steer-toward! (enemy-bearing))
            (throttle! 0.3)
            (aim-toward! (lead-bearing))
            (shoot-if-lined-up (lead-bearing) 6)
            (next-tick!)
            (burst (+ ticks 1)))))

    (again)))
