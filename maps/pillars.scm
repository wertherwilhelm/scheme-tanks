; PILLARS / a grid of small pillars: short sight lines everywhere.
; A map is a Scheme program, so a regular layout is a loop.
(define (row y)
  (let loop ((x 220))
    (if (<= x 580)
        (begin
          (block (- x 18) (- y 18) (+ x 18) (+ y 18))
          (loop (+ x 120))))))

(row 220)
(row 340)
(row 460)
(row 580)
