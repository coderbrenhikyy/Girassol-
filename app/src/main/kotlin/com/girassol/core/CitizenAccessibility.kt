package com.girassol.core

enum class CitizenCommunicationUi { AUDIO_WITH_CAPTIONS, SIGN_AND_WRITING, VISUAL_ONLY }

fun citizenCommunicationUi(speakerMute: Boolean, listenerDeaf: Boolean): CitizenCommunicationUi = when {
    speakerMute -> CitizenCommunicationUi.SIGN_AND_WRITING
    listenerDeaf -> CitizenCommunicationUi.VISUAL_ONLY
    else -> CitizenCommunicationUi.AUDIO_WITH_CAPTIONS
}

fun citizenCommunicationLabel(mode: CitizenCommunicationUi): String = when (mode) {
    CitizenCommunicationUi.AUDIO_WITH_CAPTIONS -> "Fala PT-BR com legenda disponível"
    CitizenCommunicationUi.SIGN_AND_WRITING -> "Comunicação por gestos, sinais e escrita; sem áudio"
    CitizenCommunicationUi.VISUAL_ONLY -> "Mensagem visual; não depender do canal auditivo"
}
