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
 float lod = 0.5 * log2(footprint2);
 if (major2 <= footprint2) return textureLod(tex, st, lod);
 // Average coverage along a grazing strand before the alpha test. Bound the
 // span so a subpixel sliver cannot pull in unrelated parts of the atlas.
 vec2 axis = dot(dx,dx) > dot(dy,dy) ? dx : dy;
 vec2 stride = axis / size * min(0.25, sqrt(footprint2 / major2));
 return 0.25 * (textureLod(tex, st - 1.5 * stride, lod)
              + textureLod(tex, st - 0.5 * stride, lod)
              + textureLod(tex, st + 0.5 * stride, lod)
              + textureLod(tex, st + 1.5 * stride, lod));
}
