#ifndef WI_REFLECTIONMOTION_HF
#define WI_REFLECTIONMOTION_HF

// Reproject the virtual position behind a glossy surface, fading to
// surface motion for rough reflections. Motion vectors exclude TAA jitter.
float2 ReflectionMotion(float2 uv, float depth, float2 fallback)
{
	float4 p = mul(GetCamera().inverse_view_projection, float4(uv_to_clipspace(uv), depth, 1));
	float4 previous = mul(GetCamera().previous_view_projection, p);
	if (previous.w <= 0 || depth <= 0)
		return fallback;
	float2 delta = previous.xy / previous.w - uv_to_clipspace(uv);
	delta -= GetCamera().temporalaa_jitter_prev - GetCamera().temporalaa_jitter;
	return delta * float2(0.5, -0.5);
}

#endif // WI_REFLECTIONMOTION_HF
