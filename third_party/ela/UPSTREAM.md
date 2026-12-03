# ElaWidgetTools

The desktop statically links a source copy of [ElaWidgetTools 2.0.0](https://github.com/Liniyous/ElaWidgetTools/tree/aae58f5d0d98e05eabe10c263aa7da5f2491d702/ElaWidgetTools). The upstream MIT license accompanies that code. [ElaWidgetTools license](LICENSE)

The desktop owns the workbench layout, appearance preferences, and service integration. ElaWidgetTools supplies controls, draws their themes and symbols, and retains ownership of its Qt windows and resource collection. Navigation guards and per-window history allow the desktop to control page lifetimes through the existing widget interfaces.

The original binary assets require independent redistribution terms. The bundled replacement resources support the existing icon, avatar, and backdrop entry points without distributing those binary assets. A project-wide switch to platform standard icons would touch each painting and interaction path and reduce consistency across Windows themes. The Font Awesome Free remapping keeps Ela's icon sizing, coloring, animation, and numeric identifiers. The Free Solid set uses different designs and some former icons share a representative symbol. [Resource provenance](RESOURCE-PROVENANCE.txt) · [Symbol font license](FONT-LICENSE.txt)
