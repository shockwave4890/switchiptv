#include "activity/catalog_activity.hpp"

#include <algorithm>

#include "activity/login_activity.hpp"
#include "activity/movie_info_activity.hpp"
#include "activity/player_activity.hpp"
#include "activity/search_activity.hpp"
#include "activity/series_episodes_activity.hpp"
#include "data/catalog_repository.hpp"
#include "data/storage.hpp"
#include "ui/catalog_content_view.hpp"
#include "ui/local_list_content_view.hpp"

CatalogActivity::CatalogActivity(iptv::StoredAuth auth) : auth(std::move(auth)) {}

CatalogActivity::~CatalogActivity() {
    *alive = false;
}

void CatalogActivity::logout() {
    // Cópia obrigatória: `Application::clear()` deleta TODAS as Activities
    // da pilha na hora — inclusive esta — então `this->auth` já não existe
    // mais na linha seguinte ao clear().
    iptv::StoredAuth authCopy = auth;
    iptv::clearAuth();
    brls::Application::clear();
    // Sem PIN nesta versão, redigitar tudo do zero seria bem chato — leva as
    // credenciais da sessão que acabou de sair já preenchidas no formulário.
    brls::Application::pushActivity(new LoginActivity(authCopy));
}

std::function<void(iptv::CatalogItem, std::vector<iptv::CatalogItem>)> CatalogActivity::buildOnSelect() {
    iptv::StoredAuth authCopy = auth;
    return [authCopy](iptv::CatalogItem item, std::vector<iptv::CatalogItem> items) {
        if (item.kind == iptv::ContentKind::Series) {
            brls::Application::pushActivity(new SeriesEpisodesActivity(authCopy, item));
            return;
        }

        // Filme no modo Xtream mostra ficha (enredo/elenco) antes de tocar,
        // igual `MovieInfo.tsx` — M3U não tem esse endpoint, toca direto.
        if (item.kind == iptv::ContentKind::Vod && authCopy.mode == iptv::AuthMode::Xtream) {
            brls::Application::pushActivity(new MovieInfoActivity(authCopy, item));
            return;
        }

        std::vector<iptv::CatalogItem> liveChannels;
        if (item.kind == iptv::ContentKind::Live) {
            std::copy_if(items.begin(), items.end(), std::back_inserter(liveChannels),
                          [](const iptv::CatalogItem& c) { return c.kind == iptv::ContentKind::Live; });
        }
        brls::Application::pushActivity(new PlayerActivity(authCopy, item, liveChannels));
    };
}

brls::View* CatalogActivity::createContentView() {
    iptv::StoredAuth authCopy = auth;
    auto onSelect = buildOnSelect();

    tabFrame = new brls::TabFrame();

    if (auth.mode == iptv::AuthMode::M3u) {
        tabFrame->addTab("Categories", [authCopy, onSelect]() {
            return new CatalogContentView(authCopy, iptv::ContentTab::Live, onSelect);
        });
    } else {
        tabFrame->addTab("Live TV", [authCopy, onSelect]() {
            return new CatalogContentView(authCopy, iptv::ContentTab::Live, onSelect);
        });
        tabFrame->addTab("Films", [authCopy, onSelect]() {
            return new CatalogContentView(authCopy, iptv::ContentTab::Vod, onSelect);
        });
        tabFrame->addTab("TV Series", [authCopy, onSelect]() {
            return new CatalogContentView(authCopy, iptv::ContentTab::Series, onSelect);
        });
    }

    tabFrame->addTab("Favourites", [onSelect]() {
        return new LocalListContentView(
            iptv::loadFavorites(), onSelect, "Your favorite items appear here.",
            [](const iptv::FavoriteItem& item) { iptv::toggleFavorite(item); }, "Unfavorite", "Favorites");
    });
    tabFrame->addTab("History", [onSelect]() {
        auto history = iptv::loadHistory();
        std::vector<iptv::FavoriteItem> asFavorites(history.begin(), history.end());
        return new LocalListContentView(
            asFavorites, onSelect, "What you watched appears here.",
            [](const iptv::FavoriteItem& item) { iptv::removeHistoryItem(item.id); }, "Remove from history",
            "History");
    });

    tabFrame->setAboutAction("About", [this]() { showAbout(); });
    tabFrame->setHintsText(
        "Shortcuts:\n"
        "A - Select\n"
        "B - Back\n"
        "X - FAV/UNFAV\n"
        "Y - Log Out\n"
        "R - Search\n"
        "+ - Exit App");

    return tabFrame;
}

void CatalogActivity::onContentAvailable() {
    getContentView()->registerAction("Logout", brls::BUTTON_Y, [this](brls::View*) {
        logout();
        return true;
    });
    getContentView()->registerAction("Search", brls::BUTTON_RB, [this](brls::View*) {
        triggerSearch();
        return true;
    });
    getContentView()->registerAction("Exit App", brls::BUTTON_START, [](brls::View*) {
        brls::Application::quit();
        return true;
    });

    checkForUpdates(false);
}

void CatalogActivity::triggerSearch() {
    if (!tabFrame) return;
    brls::View* active = tabFrame->getActiveTab();

    // Aba de catálogo (Ao Vivo/Filmes/Séries/Categorias): busca numa Activity
    // separada, isolada do resto da navegação (ver `search_activity.hpp`
    // pro porquê). Favoritos/Histórico continuam com o filtro local simples
    // — não tem espera de rede, então não sofre do mesmo problema.
    if (dynamic_cast<CatalogContentView*>(active)) {
        brls::Application::pushActivity(new SearchActivity(auth, buildOnSelect()));
        return;
    }
    if (auto* localView = dynamic_cast<LocalListContentView*>(active)) {
        localView->openSearch();
    }
}

void CatalogActivity::showAbout() {
    brls::Box* content = new brls::Box();
    content->setAxis(brls::Axis::COLUMN);
    content->setAlignItems(brls::AlignItems::CENTER);
    content->setPadding(20);

    brls::Image* logo = new brls::Image();
    logo->setWidth(brls::View::AUTO);
    logo->setHeight(72);
    logo->setMarginBottom(16);
    logo->setImageFromRes("img/logo_switch.png");
    content->addView(logo);

    brls::Label* text = new brls::Label();
    text->setText(
        "IPTV Player " APP_VERSION "\n\n"
        "Developed by GomGeek with assistance from Claude (Anthropic).\n\n"
        "Credits: Aurelioeb and CostelaBR.");
    text->setFontSize(brls::Application::getStyle()["brls/dialog/fontSize"]);
    text->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    text->setSingleLine(false);
    content->addView(text);

    brls::Dialog* dialog = new brls::Dialog(content);
    dialog->addButton("Check for updates", [this] { checkForUpdates(true); });
    dialog->addButton("Close", [] {});
    dialog->open();
}

void CatalogActivity::checkForUpdates(bool manual) {
    auto aliveFlag = alive;
    brls::async([this, aliveFlag, manual]() {
        iptv::UpdateCheckResult result = iptv::checkForUpdate();
        brls::sync([this, aliveFlag, manual, result]() {
            if (!*aliveFlag) return;

            if (!result.ok) {
                if (!manual) return;  // checagem silenciosa: erro de rede não deve incomodar
                brls::Dialog* dialog = new brls::Dialog("Could not check for updates.\n\n" + result.error);
                dialog->addButton("Close", [] {});
                dialog->open();
                return;
            }

            if (!result.updateAvailable) {
                if (!manual) return;
                brls::Dialog* dialog =
                    new brls::Dialog("You are already on the latest version. (" APP_VERSION ").");
                dialog->addButton("Close", [] {});
                dialog->open();
                return;
            }

            promptInstallUpdate(result);
        });
    });
}

void CatalogActivity::promptInstallUpdate(const iptv::UpdateCheckResult& update) {
    brls::Dialog* dialog = new brls::Dialog(
        "New Version Available: " + update.latestVersion + " (current: " APP_VERSION ").\n\n"
        "Download and install now? The app needs to be closed and reopened later.");
    std::string downloadUrl = update.downloadUrl;
    std::string latestVersion = update.latestVersion;
    dialog->addButton("Update", [this, downloadUrl, latestVersion] {
        performUpdateDownload(downloadUrl, latestVersion);
    });
    dialog->addButton("Not now", [] {});
    dialog->open();
}

void CatalogActivity::performUpdateDownload(const std::string& downloadUrl, const std::string& latestVersion) {
    // A caixa do diálogo tem 720px de largura FIXA (definido na própria
    // borealis, `dialogXML`, compartilhado por todo diálogo do app —
    // "Sobre", erros, etc.) — não dá pra encolher isso por fora sem
    // patchear a lib inteira. Um conteúdo pequeno só deixa a caixa
    // parecendo vazia/grande por comparação; o jeito certo é preencher
    // bem o espaço disponível em vez de tentar encolher a caixa.
    constexpr float kContentWidth = 640;
    brls::Box* progressBox = new brls::Box();
    progressBox->setAxis(brls::Axis::COLUMN);
    progressBox->setAlignItems(brls::AlignItems::CENTER);
    progressBox->setJustifyContent(brls::JustifyContent::CENTER);
    progressBox->setPadding(40);
    progressBox->setWidth(kContentWidth);

    brls::Label* label = new brls::Label();
    label->setText("Downloading update...");
    label->setFontSize(22);
    label->setMarginBottom(20);
    progressBox->addView(label);

    constexpr float kBarWidth = kContentWidth - 80;
    brls::Box* barBox = new brls::Box();
    barBox->setWidth(kBarWidth);
    barBox->setHeight(10);
    barBox->setMarginBottom(14);

    brls::Rectangle* barBg = new brls::Rectangle(nvgRGBA(255, 255, 255, 60));
    barBg->setGrow(1.0f);
    barBg->setHeight(10);
    barBg->setCornerRadius(5);
    barBox->addView(barBg);

    brls::Rectangle* barFill = new brls::Rectangle(nvgRGB(2, 177, 244));
    barFill->setPositionType(brls::PositionType::ABSOLUTE);
    barFill->setPositionTop(0);
    barFill->setPositionLeft(0);
    barFill->setHeight(10);
    barFill->setWidth(0);
    barFill->setCornerRadius(5);
    barBox->addView(barFill);
    progressBox->addView(barBox);

    brls::Label* percentLabel = new brls::Label();
    percentLabel->setFontSize(18);
    percentLabel->setText("0%");
    progressBox->addView(percentLabel);

    brls::Dialog* progressDialog = new brls::Dialog(progressBox);
    progressDialog->setCancelable(false);
    progressDialog->open();

    auto aliveFlag = alive;
    brls::async([this, aliveFlag, downloadUrl, latestVersion, progressDialog, barFill, percentLabel]() {
        auto onProgress = [aliveFlag, barFill, percentLabel](double downloaded, double total) {
            if (total <= 0) return;
            float fraction = static_cast<float>(downloaded / total);
            if (fraction > 1.0f) fraction = 1.0f;
            brls::sync([aliveFlag, barFill, percentLabel, fraction] {
                if (!*aliveFlag) return;
                barFill->setWidth(kBarWidth * fraction);
                percentLabel->setText(std::to_string(static_cast<int>(fraction * 100 + 0.5f)) + "%");
            });
        };
        iptv::UpdateInstallResult result = iptv::downloadAndInstall(downloadUrl, onProgress);
        brls::sync([this, aliveFlag, latestVersion, progressDialog, result]() {
            progressDialog->close([this, aliveFlag, latestVersion, result] {
                if (!*aliveFlag) return;

                if (!result.ok) {
                    brls::Dialog* errorDialog =
                        new brls::Dialog("Failed to download the update.\n\n" + result.error);
                    errorDialog->addButton("Close", [] {});
                    errorDialog->open();
                    return;
                }

                // A troca do arquivo em si só acontece na próxima abertura
                // (ver updater.cpp/switch_wrapper.c) — o .nro atual não
                // pode se auto-substituir enquanto está rodando. Só um
                // botão de propósito: no Switch, apertar HOME apenas
                // SUSPENDE o app (não fecha de verdade) — se o usuário
                // escolhesse "depois" e voltasse pelo HOME, essa troca
                // nunca chegaria a rodar (confirmado com usuário real:
                // "não instalou" na primeira tentativa, exatamente por
                // isso). Forçar o fechamento de verdade aqui evita essa
                // armadilha.
                brls::Dialog* doneDialog = new brls::Dialog(
                    "Version " + latestVersion +
                    " downloaded!\n\nThe app will close now to finish installing. Reopen it from the Homebrew Launcher "
                    "(not via the HOME button, which only suspends the app).");
                doneDialog->setCancelable(false);
                doneDialog->addButton("Close app now", [] { brls::Application::quit(); });
                doneDialog->open();
            });
        });
    });
}
