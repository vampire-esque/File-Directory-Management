# FileVault – Cloud Storage

A web-based file management and cloud storage application built using **C, HTML, CSS, and JavaScript**. FileVault allows users to create accounts, securely log in, upload files, organize folders, and manage their stored files through a responsive web interface.

## Features

- **User Authentication** – User registration and login.
- **Session Management** – Token-based user sessions.
- **File Upload** – Upload and store files.
- **File Management** – Rename, delete, preview, and download files.
- **Folder Management** – Create and organize folders.
- **Storage Dashboard** – View storage usage and file information.
- **Profile Management** – Update profile details and change passwords.
- **Account Management** – Delete user accounts.
- **Responsive UI** – Web interface designed for different screen sizes.
- **Docker Support** – Containerized application deployment.

## Tech Stack

| Technology | Purpose |
|---|---|
| C | Backend server and application logic |
| HTML5 | Web page structure |
| CSS3 | Styling and responsive design |
| JavaScript | Frontend interactions and API requests |
| Docker | Containerization |
| Git & GitHub | Version control |

## Project Structure

```text
File-Directory-Management/
│
├── program.c          # C backend server
├── index.html         # Main frontend page
├── style.css          # Application styling
├── script.js          # Frontend logic and API calls
├── DockerFile         # Docker configuration
├── .dockerignore      # Docker ignored files
├── .gitignore         # Git ignored files
├── package.json
├── package-lock.json
├── README.md
│
└── data/              # Local application data (not committed)
    ├── users.db
    ├── sessions.db
    └── vaults/
```

## Installation and Setup

### 1. Clone the Repository

```bash
git clone https://github.com/vampire-esque/File-Directory-Management.git
cd File-Directory-Management
```

### 2. Run Locally on Windows

Install GCC (MinGW-w64) and open the project terminal.

Compile the C backend:

```bash
gcc program.c -o filevault.exe -lws2_32
```

Start the server:

```powershell
.\filevault.exe
```

Open your browser:

```text
http://localhost:8080
```

### 3. Run Using Docker

Make sure Docker Desktop is installed and running.

Build the Docker image:

```bash
docker build -f DockerFile -t filevault .
```

Run the container:

```bash
docker run -d --name filevault -p 8080:8080 -v filevault_data:/app/data filevault
```

Open:

```text
http://localhost:8080
```

To check running containers:

```bash
docker ps
```

To view application logs:

```bash
docker logs filevault
```

To stop the container:

```bash
docker stop filevault
```

## Application Workflow

1. Open the FileVault web application.
2. Create a new user account.
3. Sign in using your credentials.
4. Create folders to organize your files.
5. Upload and manage your files.
6. Preview or download stored files.
7. Manage your profile and account settings.

## Storage

Application data is stored in the `data/` directory during local execution.

```text
data/
├── users.db
├── sessions.db
└── vaults/
    └── username/
        └── uploaded-files
```

Docker deployments use a persistent volume to retain application data.

## Security Notice

This project is developed for educational and college project purposes.

Before using it for real users or sensitive files, perform a security review covering password hashing, session security, file validation, access control, and secure deployment.

Do not commit user databases, session tokens, passwords, or private uploaded files to GitHub.

## Future Improvements

- Cloud-based file storage.
- Email verification and password recovery.
- Stronger password hashing and security.
- File sharing with access permissions.
- Advanced search and filtering.
- Improved deployment and monitoring.

## Author

**PUNIT**

GitHub: [@vampire-esque](https://
