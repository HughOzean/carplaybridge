# Homepage scene image

- Generated: 2026-11-06 (Asia/Shanghai).
- Method: built-in `image_gen` tool; no reference image, API CLI, stock photo or real-vehicle test photograph used.
- Purpose: AI-generated photorealistic illustrative scene for the homepage hero. The scene does not document PlayBridge operation or verified compatibility.
- Final asset: `public/images/playbridge-parked-scene.webp`.
- Dimensions: 1122 × 1402 pixels; 222,706 bytes (approximately 217.5 KiB).
- Processing: generated PNG converted to WebP with the existing `sharp` package, quality 88, effort 6. No dependency added.
- Visual review: parked unbranded car, no people, forest overlook, dashboard screen and mounted phone showing generic map illustrations. Both displays remain near the center for responsive cropping. No readable product text or logos visible.
- Display requirements: show a visible AI-generated concept-scene caption and descriptive alternative text; do not label this a screenshot or vehicle test.

## Final generation prompt

```text
Use case: photorealistic-natural
Asset type: website landing-page hero photograph, portrait 4:5 composition.
Primary request: A believable premium editorial photograph of the interior of a modern unbranded parked car at a quiet forest overlook, seen from the front passenger seat, focusing on a central dashboard screen and an Android-style smartphone held securely in a fixed dashboard mount. This is an illustrative imagined scene for a concept product website.
Scene/backdrop: The car is stationary, peaceful green woodland softly visible through the windshield. No people, no hands, no motion or driving.
Subject: A wide central infotainment screen in a realistic charcoal and warm gray-beige dashboard, with a neatly mounted portrait smartphone nearby. Both screens show simple generic map graphics: muted sage land, pale roads, a small route line, no readable words, no app icons, no logos, no brand names. The two displays are the clear focal point.
Style/medium: Natural high-end automotive lifestyle photography, authentic leather grain, matte plastics, subtle brushed trim, restrained glass reflections, physically plausible perspective. Not an illustration, not a glossy CGI render.
Composition/framing: Portrait 4:5 frame for the right half of a homepage hero. Keep both the center display and mounted phone together in the central 70 percent of the frame for responsive cropping. Include a little steering-wheel edge on the left for context and soft greenery above. Screens in the middle/lower-middle, camera at passenger eye level, 35mm lens, realistic proportions.
Lighting/mood: Soft diffused late afternoon daylight, calm and inviting, gentle cinematic tonal depth without harsh glare.
Color palette: Deep forest green outside, charcoal dashboard, warm gray-beige accents; natural colors complementing an ivory and dark-green website.
Constraints: No visible car branding or Apple/Google logos. No readable text, no watermark, no extra phones, no people. Do not depict any PlayBridge product UI or claim tested compatibility. Make the scene photographic, detailed, elegant and real.
```
