;; prelude.scm — helpers every brain can use. Loaded into each tank's private engine before
;; its own program. Everything here is ordinary Scheme built on the host procedures
;; (see README.md); read it as a set of examples as much as a library.

(define (clamp x lo hi)
  (if (< x lo) lo (if (> x hi) hi x)))

;; The host provides the sensors and commands (see README.md), including three that return
;; lists of rows:
;;
;;   (enemies)    every other living tank    (id x y health distance bearing)
;;   (shells)     every enemy shell in flight (x y vx vy), velocities in units per second
;;   (obstacles)  the solid blocks            (left top right bottom)

;; ---- Steering and shooting ---------------------------------------------------------------

;; Turn the hull / the turret toward an absolute bearing (as far as one tick allows).
(define (turn-toward! bearing)
  (turn! (angle-delta bearing (heading))))

(define (aim-toward! bearing)
  (aim! (angle-delta bearing (turret-heading))))

;; Is the turret within `tolerance` degrees of `bearing`?
(define (aimed-at? bearing tolerance)
  (< (abs (angle-delta bearing (turret-heading))) tolerance))

;; Bearing to where the nearest enemy will be when a shell fired now gets there.
(define (lead-bearing)
  (let ((flight-time (/ (enemy-distance) 390)))
    (bearing-to (+ (enemy-x) (* (enemy-vx) flight-time))
                (+ (enemy-y) (* (enemy-vy) flight-time)))))

;; ---- Programs written as (run) ------------------------------------------------------------
;;
;; A program that defines (run) is started as a thread. It and the host then take strict
;; turns: the host hands over at the start of a tick and waits; the program runs until it
;; calls (next-tick!), which hands back and waits for the following tick. Only one of the
;; two is ever running, so nothing here needs more care than that.

(define %turn-mutex (make-mutex 'turn))
(define %turn-changed (make-condition-variable 'turn))
(define %turn 'host)                    ; whose move it is: host or program
(define %program-thread #f)
(define %program-ended #f)

(define (%wait-until-turn who)          ; call with %turn-mutex locked
  (let wait ()
    (if (not (eq? %turn who))
        (begin
          (mutex-unlock! %turn-mutex %turn-changed)     ; unlock and sleep until signalled
          (mutex-lock! %turn-mutex)
          (wait)))))

(define (%give-turn-to who)
  (set! %turn who)
  (condition-variable-broadcast! %turn-changed))

;; End this tick: the commands given so far are final. Returns at the start of the next.
(define (next-tick!)
  (if (not (eq? (current-thread) %program-thread))
      (error "(next-tick!) is only for programs that define (run)"))
  (%give-turn-to 'host)
  (%wait-until-turn 'program))

;; Let `n` ticks pass. Commands last one tick, so the tank coasts to a stop meanwhile.
(define (wait-ticks! n)
  (if (> n 0)
      (begin (next-tick!) (wait-ticks! (- n 1)))))

;; Called by the host, once, for a program that defines (run).
(define (%start-program!)
  (define (ended!)
    (set! %program-ended #t)
    (%give-turn-to 'host)
    (mutex-unlock! %turn-mutex))
  (set! %program-thread
        (make-thread
         (lambda ()
           (mutex-lock! %turn-mutex)
           (%wait-until-turn 'program)
           ;; Whether (run) returns or fails, the host must get its turn back. A failure
           ;; is passed on: it becomes this thread's outcome, which the host collects.
           (guard (failure (#t (ended!) (raise failure)))
             (run)
             (ended!)))
         'program))
  (thread-start! %program-thread))

;; Called by the host each tick: let the program run until its next (next-tick!).
;; Returns #f once (run) has ended.
(define (%step!)
  (if %program-ended
      #f
      (begin
        (mutex-lock! %turn-mutex)
        (%give-turn-to 'program)
        (%wait-until-turn 'host)
        (mutex-unlock! %turn-mutex)
        (not %program-ended))))

;; ---- Getting around the blocks -----------------------------------------------------------

;; Steer toward `bearing`, but veer to the more open side when a block or wall is close
;; ahead. (scan b) is the distance to the first solid thing along absolute bearing b.
(define (steer-toward! bearing)
  (if (< (scan (heading)) 55)
      (turn! (if (> (scan (+ (heading) 45)) (scan (- (heading) 45))) 6 -6))
      (turn-toward! bearing)))
