// A nearly edge-on triangle can span the whole texture along one
// derivative. Isotropic mip selection then fills even fully clear tips.
// Bound the footprint by the transverse texel width for binary coverage.
vec4 sampleCutout(sampler2D tex, vec2 st) {
 vec2 size = vec2(textureSize(tex, 0));
 vec2 dx = dFdx(st) * size, dy = dFdy(st) * size;
 float major2 = max(max(dot(dx,dx), dot(dy,dy)), 1.0);
 float area = abs(dx.x * dy.y - dx.y * dy.x);
 float transverse2 = area * area / major2;
 float footprint2 = min(major2, 4.0 * max(transverse2, 1.0));
 return textureLod(tex, st, 0.5 * log2(footprint2));
}
