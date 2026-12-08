; DODGER / watch the shells in the air and step out of their way.
; (shells) lists every enemy shell as (x y vx vy), velocities in units/second.

; Will this shell pass within 45 units of us during the next second?
(define (threat? shell)
  (let* ((x (car shell)) (y (cadr shell))
         (vx (caddr shell)) (vy (cadddr shell))
         (speed-squared (+ (* vx vx) (* vy vy)))
         ; seconds until the shell is closest to us
         (t (if (> speed-squared 0)
                (/ (+ (* (- (self-x) x) vx) (* (- (self-y) y) vy)) speed-squared)
                -1)))
    (and (> t 0) (< t 1)
         (< (distance-to (+ x (* vx t)) (+ y (* vy t))) 45))))

(define (incoming)
  (let loop ((rest (shells)))
    (cond ((null? rest) #f)
          ((threat? (car rest)) (car rest))
          (else (loop (cdr rest))))))

(define (tick)
  (let ((shell (incoming)))
    (if shell
        ; Run at right angles to the shell's path. The bearing of its velocity is the
        ; bearing from us to a point one "velocity" away.
        (begin
          (turn-toward! (+ 90 (bearing-to (+ (self-x) (caddr shell))
                                          (+ (self-y) (cadddr shell)))))
          (throttle! 1)
          (say! "incoming!"))
        (begin
          (steer-toward! (+ (enemy-bearing) 60))
          (throttle! 0.5))))
  (aim-toward! (lead-bearing))
  (if (and (enemy-visible?) (aimed-at? (lead-bearing) 6))
      (fire!)))
