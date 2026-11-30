<h1>TES IV · Oblivion Remastered</h1>
<p>A private archive of <i>The Elder Scrolls IV: Oblivion Remastered</i>, Steam build <code>19115871</code>, prepared for Unreal Engine porting.</p>

<p><a href="catalog/README.md"><strong>Browse collections</strong></a> · <a href="index.html">HTML index</a> · <a href="https://github.com/kazooie64/tes4-remue/releases">Private archive volumes</a></p>

<table>
<tr><th align="left">Collection</th><th align="left">What you can pull</th></tr>
<tr><td>Native code</td><td>Ghidra pseudocode, assembly fallbacks, engine callbacks and saved analysis projects for 67 modules.</td></tr>
<tr><td>Game data</td><td>Quests, NPC schedules, placements, Blueprint bytecode and named properties from all 433,666 cooked packages.</td></tr>
<tr><td>Parts for building</td><td>Static and skinned meshes, textures, animations, audio and their links to the shipped assets.</td></tr>
</table>

<p>The archive preserves the retail files and decompiler output. Editor-only Blueprint graphs and original C++ source text were stripped during the build.</p>

<h2>Find a part</h2>
<p>Open <code>index.html</code> in a clone and select its <code>catalog</code> folder, or start the faster Python 3.11+ index below. Search 14,444,185 titles across 269 types, then use <b>Copy get</b> to retrieve an item. Downloads use your existing GitHub CLI sign-in.</p>
<pre><code>python tools/parts.py serve</code></pre>
<p>For terminal search, use <code>python tools/parts.py search SetStage</code>. For the complete offline tree, use <code>python tools/parts.py restore archive</code>. The <a href="catalog/volumes.json">release manifest</a> records filenames, volumes, sizes and SHA-256 checksums.</p>

<h2>Unreal reconstruction</h2>
<p><a href="reconstruction/OblivionParity">UE 5.9 Windows project</a> &middot; <a href="checkpoints/release-06/shared-systems-audit/qualification-release-06.json">Release 06 verification</a></p>
<p>The November 29 checkpoint earned 68 of 100 weighted parity points. The project includes source, configuration, runtime content and local build tools. The qualification record lists the tested scenarios, limits and SHA-256 hashes for its supporting files. Paths in the original project notes and logs refer to the Nitro workspace.</p>
