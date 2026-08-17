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
-- A planet may optionally carry a `moons` table. Each moon needs the same
-- core fields as above (name, orbitRadius, period, bodyRadius, color) plus:
--   anchorRadius  number, how far the moon's orbit *center* drifts from the
--                 planet (default 0 = a static orbit). When > 0 the orbit
--                 itself moves around the planet.
--   anchorPeriod  number, seconds per revolution of the drifting orbit
--                 center; required > 0 when anchorRadius > 0
--   phase         number, starting moon angle in radians (default 0)
--   anchorPhase   number, starting anchor angle in radians (default 0)
--
-- The five planets below have periods 10/20/30/40/50 s, so the average
-- orbital period is 30 s.

return {
    { name = "Vexis",    orbitRadius = 400,  period = 20, theta = 0.6, bodyRadius = 7,  color = { 232, 140,  60 } },
    { name = "Korvax",   orbitRadius = 150, period = 20, theta = 2.2, bodyRadius = 10, color = {  80, 140, 235 } },
    { name = "Lumina",   orbitRadius = 210, period = 30, theta = 4.0, bodyRadius = 9,  color = { 240, 215, 120 } },
    { name = "Thalor",   orbitRadius = 270, period = 40, theta = 5.2, bodyRadius = 12, color = { 160,  90, 215 },
      moons = {
          { name = "Thalor-I", orbitRadius = 24, period = 5,
            --anchorRadius = 0, anchorPeriod = 23, phase = 1.0, anchorPhase = 2.5,
            bodyRadius = 4, color = { 205, 175, 235 } },
      } },
    { name = "Zephyria", orbitRadius = 330, period = 50, theta = 1.2, bodyRadius = 11, color = {  90, 195, 165 } },
}
