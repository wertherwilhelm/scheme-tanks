; FORTRESS / a walled keep in the middle with four gates; hold it or besiege it.
(define low 280)
(define high 520)
(define thick 24)
(define gate 70)            ; width of each opening, centred on its wall
(define middle 400)

; One wall of the keep, running along x (horizontal? #t) or along y, with a gate in it.
(define (wall horizontal? fixed)
  (let ((first-end (- middle (/ gate 2)))
        (second-start (+ middle (/ gate 2))))
    (if horizontal?
        (begin (block low fixed first-end (+ fixed thick))
               (block second-start fixed high (+ fixed thick)))
        (begin (block fixed low (+ fixed thick) first-end)
               (block fixed second-start (+ fixed thick) high)))))

(wall #t low)                       ; north
(wall #t (- high thick))            ; south
(wall #f low)                       ; west
(wall #f (- high thick))            ; east
