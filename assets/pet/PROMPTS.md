# 月社妃 Q 版生成记录

使用内置 imagegen。人物参考为原桌宠 `neutral/kisakiB_aa.png` 和 `neutral/kisakiA_ai.png`；用户提供的蓝发女仆图片仅作 Q 版比例和画风参考。

## 首次正确人物稿

Use case: style-transfer. Asset: transparent chibi sprite sheet of 月社妃 (Tsukiyashiro Kisaki). Reference image 1 and reference image 2 are the ONLY character identity/outfit sources. Reference image 3 is ONLY a chibi proportions and drawing-style reference: do NOT copy its blue hair, blue eyes, maid costume, accessories or whale. Transform the blonde girl from references 1 and 2 into the cute big-headed approximately 2.5-head-tall chibi proportions of reference 3. Preserve Kisaki's very long golden blonde hair with peach-pink underside and fine side braid, green emerald eyes, pink side hair ribbons with thin teal trailing ribbons, white long-sleeved blouse with periwinkle sailor collar and cuffs, orange small chest bow, pale periwinkle blue double-breasted high-waisted pleated uniform dress with white stripe and ruffled hem, black opaque tights, white shoes with lavender edging. No maid headband, no apron. Front-facing full body, complete head and feet, clean anime outlines, soft cel shading. Exactly SEVEN versions of this same character, in ONE horizontal row, seven equal-width cells, same size and foot baseline, with transparent margins and no overlaps. Expressions left to right: neutral gently composed, happy smile, smug knowing smile, shy slight blush, angry restrained frown, sad quiet downcast, surprised widened eyes. Identical outfit and hair design in every cell, slight arm pose variations. Transparent background, no labels, no text, no diagram lines, no decorations. Production game sprites legible at small display size.

## 图集间距修订

Keep the exact seven blonde green-eyed Kisaki chibi characters and their corresponding facial expressions, outfits, colors, hairstyles and proportions. Re-layout them into a strict FOUR COLUMN BY TWO ROW grid of eight equal cells on a transparent canvas, leaving the bottom right eighth cell EMPTY. Reading left to right, top row neutral happy smug shy, bottom row angry sad surprised and EMPTY. Each entire character must fit within the central 70 percent of its own cell width and 85 percent of cell height, with generous transparent gutters between cells. Complete all hair curls where previously overlapping. All figures same scale. Preserve transparency, no borders, labels, text or new objects. Refine away colored edge speckles. Preserve Kisaki identity.

原立绘保留在原项目；本目录仅增加 Q 版派生素材，不替换或重绘原始文件。

## 最终透明通道修订

Background extraction ONLY. Keep exactly the seven characters in exactly the same pixel positions, same 4-column 2-row arrangement, same canvas framing, scale, outfits, expressions and complete hair. Remove ALL brown, beige, tan, gradient, glows, halos, floor shadows and black backgrounds surrounding the characters, including the empty bottom right cell. The entire background and all inter-character gutters must be fully transparent alpha=0. Clean cutout edges, fully transparent spaces between hair curls, no remaining colored matte, no new background. Preserve original character artwork unchanged. Do not enlarge or reposition anything. Output a genuine transparent sprite sheet PNG.

最终图集为 `yueshefei-expressions.png`，拆分 PNG 在 `expressions`。打包保留生成的 alpha；仅在检测裁剪边界时忽略 alpha≤8 的近乎不可见杂点。`preview.png` 为深色底合成预览，运行时使用透明 PNG / BGRA 资源。
