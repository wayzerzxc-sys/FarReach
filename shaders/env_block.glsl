layout(set=0,binding=2) uniform EnvBlock{
 vec4 skyColor;       // w = cloudCoverage
 vec4 zenithColor;    // w = cloudSpeed
 vec4 horizonColor;   // w = cloudScale
 vec4 groundColor;    // w = mountains
 vec4 fogColor;       // w = fogDensity
 vec4 fogParams;      // x = fogStart, y = fogHeight, z = sunSize, w = sunGlow
 vec4 gradeParams;    // x = toneMap, y = contrast, z = saturation, w = gamma
 vec4 balanceParams;  // x = temperature, y = tint, z = skyAmbient, w = time
 vec4 postParams;     // x = vignette, y = grain, z = chromaticAberration, w = sharpen
 vec4 bloomParams;    // x = bloomEnabled, y = threshold, z = intensity, w = scatter
 vec4 lift;           // w = exposure
 vec4 gain;           // w = cameraY
 vec4 viewportUv;     // xy = min uv, zw = max uv
 vec4 sunColor;       // w = strength
 vec4 lensParams;     // x = lensFlare, y = lensGhosts, z = lensStreak, w = motionBlur
 vec4 sunScreen;      // xy = sun vpUv (0..1), z = inFront (0/1), w = aspect
 vec4 adaptParams;    // x = autoExposure (0/1), y = adaptKey, z = adaptMin, w = adaptMax
 vec4 adaptTiming;    // x = speedUp, y = speedDown, z = dt, w = motionBlurMax
 vec4 camBasis0;      // xyz = currCamRight * (tx or halfW), w = nearPlane
 vec4 camBasis1;      // xyz = currCamDown * (ty or halfH), w = orthoFlag (0=persp, 1=ortho)
 vec4 camBasis2;      // xyz = currCamForward, w = orthoDepth (zFar - zNear)
 vec4 camDelta;       // xyz = currCamPos - prevCamPos, w = hasPrev (0/1)
 mat4 prevVP;         // previous frame camera-relative view-projection
 vec4 groundParams;   // x = style (0..4), y = roughness, z = wetness, w = gridOpacity
 vec4 skyExtra;       // x = starsDensity, y = starsBrightness, z = nebulaIntensity, w = cloudGlow
 vec4 nebulaColorA;   // rgb = nebula A, w = auroraIntensity
 vec4 nebulaColorB;   // rgb = nebula B, w = auroraSpeed
 vec4 auroraColorA;   // rgb = aurora bottom, w = auroraHeight
 vec4 auroraColorB;   // rgb = aurora top, w = body2Size (0 = hidden)
 vec4 body2Dir;       // xyz = normalized dir to body2, w = body2Glow
 vec4 body2Color;     // rgb = color, w = body2Crater (0 = star, 1 = planet/moon)
 vec4 cloudTint;      // rgb = cloud tint, w = body2Ring (0..1)
 vec4 skyOptics;      // x = horizonSharpness, y = starsSize, z = starsTwinkle, w = milkyWayIntensity
 vec4 skyFX;          // x = lightningIntensity, y = shootingStars, z = cloudAltitude, w = cloudThickness
 vec4 skyDetail;      // x = cloudWindRad, y = mountainDetail, z = auroraFold, w = godRays
 vec4 mtnColor;       // rgb = mountainColor, w = godRaysDecay
 vec4 gradeExtra;     // x = fxaa, y = scanlines, z = dofFocus, w = dofBlur
 vec4 shadowTint;     // rgb = shadow split tint, w = splitBalance
 vec4 highlightTint;  // rgb = highlight split tint, w = vignetteSoftness
 vec4 vignetteColor;  // rgb = vignette tint color, w = emissiveBoost
 vec4 iblParams;      // x = effectiveIblIntensity, y = aoEnabled (0/1), z = aoIntensity, w = aoPower
 vec4 aoParams;        // x = aoRadius, y = MSAA 4x, z = underwaterDepth, w = underwaterAbsorption
 vec4 underwaterColor; // rgb = water tint color, w = underwater active (0/1)
 vec4 waterPlane;      // x = surfaceY - camY, y = halfX, z = halfZ, w = nearWaterActive (0/1)
 vec4 waterCenter;     // xyz = waterOrigin - camPos, w = waterTime
 vec4 waterWave;       // x = amplitude, y = wavelength, z = speed, w = steepness
 vec4 waterWind;       // xy = normalized windDir, zw = flowVelXZ (m/s)
 vec4 probeCenter;     // xyz = camera-relative min corner, w = enabled (0/1)
 vec4 probeInvSize;    // xyz = 1/size, w = bounceStrength
 vec4 probeCellSize;   // xyz = cellSize, w = depthOctRes
 vec4 probeDims;       // xyz = dims, w = hasDepthMoments (0/1)
 vec4 cloudOrigin;     // xy = wrapped camPos.xz cloud UV, z = camSunCloudTrans, w = overcastFill
} env;

// Bias was tuned for a depth span of 2 * receiverRadius + 0.75 * shadowRadius.
// Preserve its world-space length when extending the sunward clip plane.
// The orthographic Z row stores (sunDir, receiverRadius) / depthSpan.
float cascadeBiasScale(mat4 vp, vec4 sunDir) {
 vec3 depthAxis = vec3(vp[0].z, vp[1].z, vp[2].z);
 return 2.0 * vp[3].z + 0.75 * sunDir.w * dot(depthAxis, sunDir.xyz);
}

// Smooth optical path: no clear sphere moving with the camera.
// At d >> start this approaches d - start. Zero start stays linear.
float fogPathLength(float d) {
 float start = max(env.fogParams.x, 0.0);
 return d * (d / max(d + start, 1e-6));
}
