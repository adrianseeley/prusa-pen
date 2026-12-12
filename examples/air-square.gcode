; Remove the pen and make sure the carriage clears the bed at its present height.
; Home X and Y and trace a 20 mm square. Z stays stationary.
G90
G28 X Y
G1 X115 Y95 F1200
G1 X135 Y95 F900
G1 X135 Y115
G1 X115 Y115
G1 X115 Y95
M400
