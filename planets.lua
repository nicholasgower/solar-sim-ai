-- Planet orbit data for solar-sim.
--
-- The script must return a table of planet tables. Each planet needs:
--   name         string,  unique label
--   orbitRadius  number,  orbit radius in reference pixels (1080p window),
--                         scaled to the current window height at render time
--   period       number,  seconds per revolution (> 0)
--   theta        number,  starting angle in radians
--   bodyRadius   number,  planet radius in reference pixels (> 0)
--   color        table,   { r, g, b } with each channel in 0..255
--
-- The five planets below have periods 10/20/30/40/50 s, so the average
-- orbital period is 30 s.

return {
    { name = "Vexis",    orbitRadius = 400,  period = 20, theta = 0.6, bodyRadius = 7,  color = { 232, 140,  60 } },
    { name = "Korvax",   orbitRadius = 150, period = 20, theta = 2.2, bodyRadius = 10, color = {  80, 140, 235 } },
    { name = "Lumina",   orbitRadius = 210, period = 30, theta = 4.0, bodyRadius = 9,  color = { 240, 215, 120 } },
    { name = "Thalor",   orbitRadius = 270, period = 40, theta = 5.2, bodyRadius = 12, color = { 160,  90, 215 } },
    { name = "Zephyria", orbitRadius = 330, period = 50, theta = 1.2, bodyRadius = 11, color = {  90, 195, 165 } },
}
