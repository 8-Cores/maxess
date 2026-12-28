.class public final Lcom/termux/overlay/OverlayMenuInstaller;
.super Ljava/lang/Object;
.source "OverlayMenuInstaller.java"

.method public static install(Landroid/content/Context;Landroid/view/ContextMenu;)V
    .locals 3

    new-instance v0, Lcom/termux/overlay/OverlayMenuClickListener;
    invoke-direct {v0, p0}, Lcom/termux/overlay/OverlayMenuClickListener;-><init>(Landroid/content/Context;)V

    const-string v1, "Show test rectangle"
    invoke-interface {p1, v1}, Landroid/view/ContextMenu;->add(Ljava/lang/CharSequence;)Landroid/view/MenuItem;
    move-result-object v2

    invoke-interface {v2, v0}, Landroid/view/MenuItem;->setOnMenuItemClickListener(Landroid/view/MenuItem$OnMenuItemClickListener;)Landroid/view/MenuItem;
    return-void
.end method
