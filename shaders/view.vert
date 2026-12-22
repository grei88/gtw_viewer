#version 440
// Ein Dreieck über das ganze Fenster.
layout(std140, binding = 0) uniform Params {
    mat4 clip;
    vec4 view;     // Bildkoordinate links oben, Bildpixel je Bildschirmpixel, Fensterhöhe
    vec4 image;    // Bildgröße, Fensterbreite, Glätten
    vec4 excerpt;  // Lage im Bild, Binning, Skalierung der Werte
    vec4 kind;     // Größe des Ausschnitts, 0 Mono / 1 Bayer / 2 RGB / -1 kein Bild
    vec4 tone;     // Schwarzpunkt, Verstärkung, Gamma
    vec4 red;      // Lage von Rot im Bayer-Muster, Markieren von Über- und Unterbelichtung
    vec4 cross;    // Fadenkreuz in Bildschirmpixeln, halbe Streifenbreite, 1 wenn sichtbar
};
layout(location = 0) out vec2 pixel;

void main() {
    vec2 p = vec2(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0);
    pixel = vec2(p.x + 1.0, 1.0 - p.y) * 0.5 * vec2(image.z, view.w);
    gl_Position = clip * vec4(p, 0.0, 1.0);
}
