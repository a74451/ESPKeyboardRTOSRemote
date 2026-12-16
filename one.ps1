$outputFile = "destino.txt"

# 1. Gera a árvore de diretórios
"=== ESTRUTURA DO PROJETO ===" | Out-File -FilePath $outputFile -Encoding utf8
tree /f | Out-File -FilePath $outputFile -Append -Encoding utf8
"`n==========================================`n" | Out-File -FilePath $outputFile -Append -Encoding utf8

# 2. Busca os arquivos específicos
$files = @()
$files += Get-ChildItem -Path . -Filter *.md
$files += Get-ChildItem -Path . -Filter *.ino
$files += Get-ChildItem -Path . -Filter *.h
if (Test-Path "profiles") {
    $files += Get-ChildItem -Path "profiles" -Filter *.json
}
if (Test-Path "web") {
    $files += Get-ChildItem -Path "web" -Filter *.*
}

# 3. Processa cada arquivo adicionando o cabeçalho e o conteúdo
foreach ($file in $files) {
    # Obtém o caminho relativo do arquivo para o cabeçalho
    $relativePath = Resolve-Path -Relative $file.FullName
    
    # Escreve o cabeçalho
    "`n=== ARQUIVO: $relativePath ===`n" | Out-File -FilePath $outputFile -Append -Encoding utf8
    
    # Adiciona o conteúdo do arquivo
    Get-Content -Path $file.FullName | Out-File -FilePath $outputFile -Append -Encoding utf8
    
    # Adiciona linhas em branco para espaçamento
    "`n" | Out-File -FilePath $outputFile -Append -Encoding utf8
}

Write-Host "Processo concluído. O conteúdo foi consolidado em $outputFile."