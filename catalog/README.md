<h1>Collection directory</h1>
<p>Find a collection with your browser’s page search. The interactive index also searches individual titles, paths and types.</p>
<pre><code>python tools/parts.py serve</code></pre>
<h2>Native code</h2>
<table><tr><th align="left">Collection</th><th align="right">Entries</th><th align="left">Search by type</th></tr>
<tr><td>Native functions</td><td align="right">1,029,707</td><td><code>python tools/parts.py search --type "Native function" --limit 10</code></td></tr>
<tr><td>Assembly fallbacks</td><td align="right">84</td><td><code>python tools/parts.py search --type "Native assembly" --limit 10</code></td></tr>
<tr><td>External declarations</td><td align="right">10,873</td><td><code>python tools/parts.py search --type "External declaration" --limit 10</code></td></tr>
<tr><td>Script commands</td><td align="right">371</td><td><code>python tools/parts.py search --type "Script command" --limit 10</code></td></tr>
<tr><td>C++ types</td><td align="right">2,142</td><td><code>python tools/parts.py search --type "C++ type" --limit 10</code></td></tr>
<tr><td>Blueprint bytecode</td><td align="right">9,886</td><td><code>python tools/parts.py search --type "Blueprint bytecode" --limit 10</code></td></tr>
<tr><td>Shaders</td><td align="right">10,978</td><td><code>python tools/parts.py search --type "Shader assembly" --limit 10</code></td></tr>
</table>
<h2>Game data</h2>
<table><tr><th align="left">Collection</th><th align="right">Entries</th><th align="left">Search by type</th></tr>
<tr><td>Quests</td><td align="right">800</td><td><code>python tools/parts.py search --type "Quest" --limit 10</code></td></tr>
<tr><td>Quest stages</td><td align="right">6,489</td><td><code>python tools/parts.py search --type "Quest stage" --limit 10</code></td></tr>
<tr><td>NPCs</td><td align="right">5,309</td><td><code>python tools/parts.py search --type "NPC" --limit 10</code></td></tr>
<tr><td>AI packages</td><td align="right">7,764</td><td><code>python tools/parts.py search --type "AI package" --limit 10</code></td></tr>
<tr><td>Placed actors</td><td align="right">2,364</td><td><code>python tools/parts.py search --type "Placed actor" --limit 10</code></td></tr>
<tr><td>Worlds</td><td align="right">15,689</td><td><code>python tools/parts.py search --type "World" --limit 10</code></td></tr>
<tr><td>Mapped objects</td><td align="right">9,716,288</td><td><code>python tools/parts.py search --type "Unreal object" --limit 10</code></td></tr>
<tr><td>Gameplay scripts</td><td align="right">20,237</td><td><code>python tools/parts.py search --type "Gameplay script" --limit 10</code></td></tr>
<tr><td>Material instances</td><td align="right">41,693</td><td><code>python tools/parts.py search --type "MaterialInstanceConstant" --limit 10</code></td></tr>
</table>
<h2>Parts for building</h2>
<table><tr><th align="left">Collection</th><th align="right">Entries</th><th align="left">Search by type</th></tr>
<tr><td>Static meshes</td><td align="right">27,675</td><td><code>python tools/parts.py search --type "Static mesh" --limit 10</code></td></tr>
<tr><td>Skinned meshes</td><td align="right">2,661</td><td><code>python tools/parts.py search --type "Skinned mesh" --limit 10</code></td></tr>
<tr><td>Textures</td><td align="right">16,426</td><td><code>python tools/parts.py search --type "Texture" --limit 10</code></td></tr>
<tr><td>Bone animations</td><td align="right">3,936</td><td><code>python tools/parts.py search --type "Bone animation" --limit 10</code></td></tr>
<tr><td>Bone channels</td><td align="right">4,278</td><td><code>python tools/parts.py search --type "Bone channels" --limit 10</code></td></tr>
<tr><td>Skeletons</td><td align="right">4,557</td><td><code>python tools/parts.py search --type "Skeleton" --limit 10</code></td></tr>
<tr><td>Audio</td><td align="right">100,000</td><td><code>python tools/parts.py search --type "Audio" --limit 10</code></td></tr>
<tr><td>Cinematics</td><td align="right">24</td><td><code>python tools/parts.py search --type "Movie" --limit 10</code></td></tr>
<tr><td>Legacy meshes</td><td align="right">9,574</td><td><code>python tools/parts.py search --type "Legacy mesh" --limit 10</code></td></tr>
<tr><td>Legacy textures</td><td align="right">19,170</td><td><code>python tools/parts.py search --type "Legacy texture" --limit 10</code></td></tr>
<tr><td>Legacy animations</td><td align="right">2,311</td><td><code>python tools/parts.py search --type "Legacy animation" --limit 10</code></td></tr>
<tr><td>Legacy audio</td><td align="right">96,028</td><td><code>python tools/parts.py search --type "Legacy audio" --limit 10</code></td></tr>
</table>
<h2>Retrieve an item</h2>
<p>Each search result gives a kind and a stable key. Supply both to <code>get</code> to retrieve that one item. These commands write to a new output filename.</p>
<pre><code>python tools/parts.py get native "b7be7e6ebe9424f6@ram:0x146a1b570" --out SetStage.c
python tools/parts.py get ue-export "394263#0" --out AkatoshBoots.json</code></pre>
<p><a href="../index.html">HTML index</a> · <a href="index.json">Machine-readable type index</a> · <a href="volumes.json">Release manifest</a></p>
